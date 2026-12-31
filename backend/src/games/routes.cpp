#include "ansekai/games/routes.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/jams/jams.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/accounts.hpp"
#include "ansekai/game_mail/post.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/players/stopped.hpp"
#include "ansekai/players/tokens.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::games::ChangePlan;
using ansekai::games::CreateGame;
using ansekai::games::Game;
using ansekai::games::GameDetail;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxNameSize = 60;
constexpr int kMaxTokenDays = 3650;
constexpr int kMinGuestDays = 30;
constexpr int kMaxGuestDays = 3650;
constexpr int kPlayersPerPage = 25;
constexpr std::size_t kMinPlayerPassword = 8;
constexpr std::size_t kMaxPlayerPassword = 128;
constexpr std::size_t kMaxGoogleClients = 10; // Web, Android, iOS and a few more, each platform has its own client
constexpr std::size_t kMaxGoogleClientSize = 200;
constexpr std::string_view kGoogleClientEnd = ".apps.googleusercontent.com";
constexpr int kMaxPlayerPage = 1000000;
constexpr std::size_t kMaxSearchSize = 254;

constexpr int64_t kMaxExclusiveDelay = 30 * 24 * 60 * 60;

namespace
{
    // Down means that gossip lost the home of the game, its pages wait until it comes back
    json game_json(const Game &game)
    {
        bool remote = !game.home.empty() && game.home != ansekai::site::settings()->node_name;

        return {{"id", game.id}, {"name", game.name}, {"createdAt", game.created_at}, {"region", game.region},
                {"pending", game.state == "pending"}, {"locked", game.locked}, {"jam", game.jam.empty() ? json(nullptr) : json(game.jam)}, {"down", remote && ansekai::network::homes::down(game.home)}};
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // Cut the spaces around a name, a name with control characters gives empty text
    std::string clean_name(const std::string &name)
    {
        auto first = name.find_first_not_of(' ');

        if (first == std::string::npos || std::ranges::any_of(name, [](unsigned char letter) { return letter < 32 || letter == 127; }))
        {
            return "";
        }

        return name.substr(first, name.find_last_not_of(' ') - first + 1);
    }

    Response list(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        json games = json::array();

        for (const Game &game : ansekai::games::list_games(ansekai::db::thread_connection(), user->id))
        {
            games.push_back(game_json(game));
        }

        return {.body = json{{"games", games}}.dump()};
    }

    // How players of a game sign in or keep their tokens changed, the owner hears it
    void tell_security_change(const std::string &user_id, const std::string &game_id, json values)
    {
        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT name FROM games WHERE id = $1", {game_id});

        values["game"] = rows.empty() ? "" : *rows.front()[0];
        ansekai::mail::send_to_user(database, user_id, ansekai::mail::templates::kSecurityChanged, values);
    }

    Response create(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string name = clean_name(text_field(body, "name"));

        if (name.empty() || name.size() > kMaxNameSize)
        {
            return error_response(400, "invalid_name");
        }

        // The region is picked once, the game stays on a server of it for life
        auto &database = ansekai::db::thread_connection();
        std::string region = text_field(body, "region");
        auto home = ansekai::network::homes::place(database, region);

        if (!home)
        {
            return home.error();
        }

        Game game;
        ansekai::db::Transaction transaction(database);

        switch (ansekai::games::create_game(database, user->id, name, text_field(body, "jam"), game))
        {
        case CreateGame::NameTaken:
            return error_response(409, "name_taken");
        case CreateGame::LimitReached:
            return error_response(403, "game_limit");
        case CreateGame::UnknownJam:
            return error_response(404, "unknown_jam");
        case CreateGame::JamPlaceTaken:
            return error_response(409, "jam_place_taken");
        case CreateGame::Done:
            break;
        }

        // The admin may have switched the server off, taken it out or renamed its region while the game waited for the account
        while (!ansekai::network::homes::hold(database, *home))
        {
            home = ansekai::network::homes::place(database, region);

            if (!home)
            {
                return home.error();
            }
        }

        bool remote = home->name != ansekai::site::settings()->node_name;

        game.home = home->name;
        game.region = home->region;
        game.state = remote ? "pending" : "ready";
        database.query("UPDATE games SET home = $1, region = $2, state = $3 WHERE id = $4", {game.home, game.region, game.state, game.id});

        // The account is free again before the home is asked, a slow home doesn't hold the next game of the account
        transaction.commit();

        // A home that doesn't answer leaves the game pending, the main tries again for a while and drops it if it never comes
        if (remote && !ansekai::network::homes::open_remote(database, home->name, game.id))
        {
            game.state = "ready";
        }

        ansekai::mail::send_to_user(database, user->id, ansekai::mail::templates::kGameCreated, {{"game", game.name}, {"region", game.region}});

        return {.status = game.state == "ready" ? 201 : 202, .body = json{{"game", game_json(game)}}.dump()};
    }


    Response detail(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = request.query_value("id");
        auto game = is_uuid(id) ? ansekai::games::find_game(ansekai::db::thread_connection(), user->id, id) : std::nullopt;

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        json auth = ansekai::games::module_json(game->auth);

        auth["token"] = {{"type", game->token_type}, {"days", game->token_days}, {"publicKey", game->token_public_key}};

        json body = {{"id", game->id},
                     {"name", game->name},
                     {"createdAt", game->created_at},
                     {"region", *ansekai::db::thread_connection().query("SELECT region FROM games WHERE id = $1", {game->id}).front()[0]},
                     {"locked", !ansekai::db::thread_connection().query("SELECT 1 FROM games WHERE id = $1 AND locked_at IS NOT NULL", {game->id}).empty()},
                     {"apiKey", game->api_key},
                     {"modules", {{"auth", auth}, {"data", ansekai::games::module_json(game->data)}, {"realtime", ansekai::games::module_json(game->realtime)}, {"plugins", ansekai::games::module_json(game->plugins)}, {"storage", ansekai::games::module_json(game->storage)}, {"cache", ansekai::games::module_json(game->cache)}, {"content", ansekai::games::module_json(game->content)}}},
                     {"authMethods", {{"emailPassword", game->email_password}, {"guest", game->guest}, {"guestDays", game->guest_days}, {"google", game->google}, {"googleClients", game->google_clients}}},
                     {"sdks", game->sdks}};

        // Its settings pick the jam it is for. Only the main knows the jams, and a program with access to this game doesn't hear of the other ones
        if (ansekai::site::settings()->role != "node" && request.header("Authorization").empty())
        {
            body.update(ansekai::jams::choice_of(ansekai::db::thread_connection(), user->id, user->plan, game->id));
        }

        return {.body = json{{"game", body}}.dump()};
    }

    // A deleted game stops at once: its clients are refused and its loops stop, on its home too
    // Its players, data and files go after 60 days, its record and its usage stay for the bills
    // The owner picks a game of those the plan has no room for to stay open, the game that comes last among the open ones is locked instead
    Response keep_open(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (user->hold == "suspended")
        {
            return error_response(403, "account_suspended");
        }

        std::string id = text_field(body, "gameId");
        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(id) || database.query("SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL AND locked_at IS NOT NULL", {id, user->id}).empty())
        {
            return error_response(404, "game_not_found");
        }

        database.query("UPDATE games SET preferred_at = now() WHERE id = $1", {id});
        ansekai::games::enforce_game_limit(database, user->id);

        return {.body = "{}"};
    }

    Response delete_game(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        auto &database = ansekai::db::thread_connection();
        auto rows = is_uuid(id) ? database.query("SELECT name, home FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {id, user->id}) : ansekai::db::Rows{};

        if (rows.empty())
        {
            return error_response(404, "game_not_found");
        }

        // The name typed again, a game isn't deleted by a slip
        if (text_field(body, "name") != *rows.front()[0])
        {
            return error_response(400, "name_mismatch");
        }

        const std::string &home = *rows.front()[1];
        bool remote = !home.empty() && home != ansekai::site::settings()->node_name;
        auto deleted = database.query("UPDATE games SET deleted_at = now(), home_stopped = $2 WHERE id = $1 "
                                      "RETURNING to_char(deleted_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                                      "to_char((deleted_at + interval '60 days') AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
                                      {id, remote ? "false" : "true"});

        if (remote)
        {
            ansekai::network::homes::stop_remote(database, home, id, user->id);
        }
        else
        {
            ansekai::loops::stop_game(id);
            ansekai::players::stop_clients(id);
            ansekai::cache::drop_game(ansekai::db::id(id));
            ansekai::game_mail::forget_logins(database, ansekai::db::id(id));
        }

        // Its address of ours rests, or is free when nobody ever got a mail from it. Only the main knows the names, wherever the game lived
        ansekai::game_mail::post::release_name(database, ansekai::db::id(id));

        // The place of its jam is free for another one
        database.query("UPDATE jam_members SET game_id = NULL WHERE game_id = $1", {id});

        // A place opened: the oldest locked game is let go
        ansekai::games::enforce_game_limit(database, user->id);
        ansekai::mail::send_to_user(database, user->id, ansekai::mail::templates::kGameDeleted, {{"game", *rows.front()[0]}, {"purge", deleted.front()[1]->substr(0, 10)}});

        return {.body = json{{"deletedAt", *deleted.front()[0]}, {"purgeAt", *deleted.front()[1]}}.dump()};
    }

    Response change_module(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        std::string module = text_field(body, "module");
        std::string mode = text_field(body, "mode");
        std::string delivery = text_field(body, "delivery");
        std::string encryption = text_field(body, "encryption");
        std::string key_exchange = text_field(body, "keyExchange");
        auto sdk_access = body.find("sdkAccess");
        auto exclusive = body.find("exclusive");
        auto exclusive_in = body.find("exclusiveIn");
        auto browser = body.find("browser");

        if (!ansekai::games::known_module(module) && !(is_uuid(id) && ansekai::games::module_in_game(ansekai::db::thread_connection(), id, module)))
        {
            return error_response(400, "invalid_module");
        }

        if (!ansekai::games::allowed_mode(module, mode))
        {
            return error_response(400, "invalid_mode");
        }

        if (!ansekai::games::allowed_delivery(module, delivery))
        {
            return error_response(400, "invalid_delivery");
        }

        if (!ansekai::games::known_encryption(encryption))
        {
            return error_response(400, "invalid_encryption");
        }

        if (!ansekai::games::known_key_exchange(key_exchange))
        {
            return error_response(400, "invalid_key_exchange");
        }

        if (sdk_access != body.end() && !sdk_access->is_boolean())
        {
            return error_response(400, "invalid_sdk_access");
        }

        if (exclusive != body.end() && !exclusive->is_boolean())
        {
            return error_response(400, "invalid_exclusive");
        }

        // Up to 30 days, so the clients that are online have time to learn the new connection
        if (exclusive_in != body.end() && (!exclusive_in->is_number_integer() || exclusive_in->get<int64_t>() < 0 || exclusive_in->get<int64_t>() > kMaxExclusiveDelay))
        {
            return error_response(400, "invalid_exclusive_in");
        }

        // What browsers take while the module is on TCP or UDP, left out it stays as it is
        std::vector<std::string> browser_modes;

        if (browser != body.end())
        {
            std::vector<std::string> asked;

            for (const auto &item : browser->is_array() ? *browser : json::array({nullptr}))
            {
                asked.push_back(item.is_string() ? item.get<std::string>() : "");
            }

            browser_modes = ansekai::games::browser_modes_of(asked);

            if (browser_modes.empty())
            {
                return error_response(400, "invalid_browser");
            }
        }

        std::optional<int> exclusive_change;

        if (exclusive != body.end())
        {
            exclusive_change = !exclusive->get<bool>() ? -1 : exclusive_in == body.end() ? 0 : static_cast<int>(exclusive_in->get<int64_t>());
        }

        if (!is_uuid(id) || !ansekai::games::set_module(ansekai::db::thread_connection(), user->id, id, module, mode, delivery, encryption, key_exchange, sdk_access == body.end() || sdk_access->get<bool>(),
                                                                    exclusive_change, browser_modes))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }

    Response change_limits(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        std::string module = text_field(body, "module");
        auto limits = body.find("limits");

        if (!ansekai::games::known_module(module) && !(is_uuid(id) && ansekai::games::module_in_game(ansekai::db::thread_connection(), id, module)))
        {
            return error_response(400, "invalid_module");
        }

        if (limits == body.end() || !ansekai::limits::parse_policy(*limits))
        {
            return error_response(400, "invalid_limits");
        }

        if (!is_uuid(id) || !ansekai::games::set_module_limits(ansekai::db::thread_connection(), user->id, id, module, limits->dump()))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }

    Response player_list(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = request.query_value("id");
        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(id) || !ansekai::games::find_game(database, user->id, id))
        {
            return error_response(404, "game_not_found");
        }

        std::string search = request.query_value("search");
        std::string page_text = request.query_value("page");
        int page_number = 1;
        auto parsed = std::from_chars(page_text.data(), page_text.data() + page_text.size(), page_number);

        if (search.size() > kMaxSearchSize || (!page_text.empty() && (parsed.ec != std::errc() || parsed.ptr != page_text.data() + page_text.size())) || page_number < 1 || page_number > kMaxPlayerPage)
        {
            return error_response(400, "invalid_request");
        }

        auto page = ansekai::players::list_players(database, id, search, (page_number - 1) * kPlayersPerPage, kPlayersPerPage);

        json rows = json::array();

        for (const auto &row : page.players)
        {
            rows.push_back({{"id", row.id},
                            {"email", row.email.empty() ? json(nullptr) : json(row.email)},
                            {"guest", row.email.empty()},
                            {"google", row.google},
                            {"verified", row.verified},
                            {"createdAt", row.created_at},
                            {"lastSignInAt", row.last_sign_in_at.empty() ? json(nullptr) : json(row.last_sign_in_at)},
                            {"activeSessions", row.active_sessions}});
        }

        return {.body = json{{"players", rows},
                          {"total", page.total},
                          {"page", page_number},
                          {"perPage", kPlayersPerPage},
                          {"stats", {{"players", page.all_players}, {"signedIn", page.signed_in}, {"newThisWeek", page.new_this_week}}}}
                         .dump()};
    }

    // The three actions on a player share these checks, only the owner of the game reaches them
    Response player_action(const Request &request, const std::function<bool(ansekai::db::Database &, const std::string &, const std::string &, const json &)> &run)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string game = text_field(body, "gameId");
        std::string player = text_field(body, "playerId");
        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(game) || !ansekai::games::find_game(database, user->id, game))
        {
            return error_response(404, "game_not_found");
        }

        if (!is_uuid(player) || !run(database, game, player, body))
        {
            return error_response(404, "player_not_found");
        }

        return {.body = "{}"};
    }

    // For a player who lost the mailbox or typed the address wrong. The owner can set any password already, this gives no new power over an account
    Response change_player_email(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        std::string email = ansekai::auth::normalize_email(body.is_object() ? text_field(body, "email") : "");

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        bool taken = false;
        Response response = player_action(request, [&email, &taken](ansekai::db::Database &database, const std::string &game, const std::string &player, const json &)
        {
            auto done = ansekai::players::set_email(database, game, player, email);

            taken = done == ansekai::players::Upgrade::EmailTaken;

            return done == ansekai::players::Upgrade::Done;
        });

        return taken ? error_response(409, "email_taken") : response;
    }

    Response change_player_password(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        std::string password = body.is_object() ? text_field(body, "password") : "";

        if (password.size() < kMinPlayerPassword || password.size() > kMaxPlayerPassword)
        {
            return error_response(400, "invalid_password");
        }

        return player_action(request, [&password](ansekai::db::Database &database, const std::string &game, const std::string &player, const json &)
        {
            return ansekai::players::reset_password(database, game, player, password);
        });
    }

    Response change_tokens(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        std::string type = text_field(body, "type");
        auto days = body.find("days");

        if (!ansekai::players::known_token_type(type) || days == body.end() || !days->is_number_integer() || *days < 0 || *days > kMaxTokenDays)
        {
            return error_response(400, "invalid_token_settings");
        }

        if (!is_uuid(id) || !ansekai::games::set_token_settings(ansekai::db::thread_connection(), user->id, id, type, days->get<int>()))
        {
            return error_response(404, "game_not_found");
        }

        tell_security_change(user->id, id, {{"change", "tokens"}, {"type", type}, {"days", days->get<int>()}});

        return {.body = "{}"};
    }

    // 0 turns the cleanup off, a short time would delete players that only paused
    bool guest_days_valid(int days)
    {
        return days == 0 || (days >= kMinGuestDays && days <= kMaxGuestDays);
    }

    Response change_guest_cleanup(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        auto days = body.find("days");

        if (days == body.end() || !days->is_number_integer() || !guest_days_valid(days->get<int>()))
        {
            return error_response(400, "invalid_guest_days");
        }

        if (!is_uuid(id) || !ansekai::games::set_guest_days(ansekai::db::thread_connection(), user->id, id, days->get<int>()))
        {
            return error_response(404, "game_not_found");
        }

        tell_security_change(user->id, id, {{"change", "guest_cleanup"}, {"days", days->get<int>()}});

        return {.body = "{}"};
    }

    // What a cleanup with these days would delete now, the panel shows it before it is turned on
    Response idle_guests(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = request.query_value("id");
        std::string days_text = request.query_value("days");
        int days = 0;
        auto parsed = std::from_chars(days_text.data(), days_text.data() + days_text.size(), days);

        if (parsed.ec != std::errc() || parsed.ptr != days_text.data() + days_text.size() || days == 0 || !guest_days_valid(days))
        {
            return error_response(400, "invalid_guest_days");
        }

        auto count = is_uuid(id) ? ansekai::games::count_idle_guests(ansekai::db::thread_connection(), user->id, id, days) : std::nullopt;

        if (!count)
        {
            return error_response(404, "game_not_found");
        }

        return {.body = json{{"guests", *count}}.dump()};
    }

    // A client id of Google, like 1234-abcd.apps.googleusercontent.com, it goes into an array so nothing else may pass
    bool google_client_valid(const std::string &id)
    {
        if (id.size() > kMaxGoogleClientSize || !id.ends_with(kGoogleClientEnd) || id.size() == kGoogleClientEnd.size())
        {
            return false;
        }

        return std::ranges::all_of(id, [](unsigned char letter) { return std::isalnum(letter) || letter == '-' || letter == '.' || letter == '_'; });
    }

    Response change_google_clients(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        auto clients = body.find("clientIds");
        std::vector<std::string> ids;

        if (clients == body.end() || !clients->is_array() || clients->size() > kMaxGoogleClients)
        {
            return error_response(400, "invalid_google_clients");
        }

        for (const auto &client : *clients)
        {
            if (!client.is_string() || !google_client_valid(client.get<std::string>()))
            {
                return error_response(400, "invalid_google_clients");
            }

            if (!std::ranges::contains(ids, client.get<std::string>()))
            {
                ids.push_back(client.get<std::string>());
            }
        }

        if (!is_uuid(id) || !ansekai::games::set_google_clients(ansekai::db::thread_connection(), user->id, id, ids))
        {
            return error_response(404, "game_not_found");
        }

        tell_security_change(user->id, id, {{"change", "google_clients"}, {"clientIds", ids}});

        return {.body = "{}"};
    }

    Response change_auth_method(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        std::string method = text_field(body, "method");
        auto enabled = body.find("enabled");

        if (!ansekai::games::known_auth_method(method) || enabled == body.end() || !enabled->is_boolean())
        {
            return error_response(400, "invalid_method");
        }

        if (!is_uuid(id) || !ansekai::games::set_auth_method(ansekai::db::thread_connection(), user->id, id, method, enabled->get<bool>()))
        {
            return error_response(404, "game_not_found");
        }

        tell_security_change(user->id, id, {{"change", "auth_method"}, {"method", method}, {"enabled", enabled->get<bool>()}});

        return {.body = "{}"};
    }

    Response change_sdks(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto sdks = body.find("sdks");
        std::vector<std::string> chosen;

        if (sdks == body.end() || !sdks->is_array())
        {
            return error_response(400, "invalid_sdks");
        }

        for (const json &sdk : *sdks)
        {
            if (!sdk.is_string() || !ansekai::games::known_sdk(sdk.get<std::string>()))
            {
                return error_response(400, "invalid_sdks");
            }

            if (!std::ranges::contains(chosen, sdk.get<std::string>()))
            {
                chosen.push_back(sdk.get<std::string>());
            }
        }

        std::string id = text_field(body, "gameId");

        if (!is_uuid(id) || !ansekai::games::set_sdks(ansekai::db::thread_connection(), user->id, id, chosen))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = json{{"sdks", chosen}}.dump()};
    }

    Response set_plan(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string plan = text_field(body, "plan");

        // One that isn't sold is a gift of the admin, whatever it costs
        if (!ansekai::auth::sellable_plan(plan))
        {
            return error_response(400, "invalid_plan");
        }

        // Everyone has every limit lifted, there is nothing to change
        if (ansekai::auth::everyone_unlimited())
        {
            return error_response(403, "plans_off");
        }

        // A plan paid through Paddle changes through Paddle, the subscription would go on charging for the old one
        if (ansekai::billing::subscribed(ansekai::db::thread_connection(), user->id))
        {
            return error_response(409, "subscription_active");
        }

        // A plan that costs more is bought on the payment page, only a cheaper one changes here
        if (ansekai::auth::plan_or_free(plan).cents > ansekai::auth::plan_or_free(user->plan).cents)
        {
            return error_response(402, "payment_required");
        }

        ChangePlan result = ansekai::games::change_plan(ansekai::db::thread_connection(), user->id, plan);

        if (result == ChangePlan::UnknownPlan)
        {
            return error_response(400, "invalid_plan");
        }

        if (result != ChangePlan::Done)
        {
            return error_response(409, result == ChangePlan::TooManyGames ? "too_many_games" : "too_much_data");
        }

        ansekai::loops::apply_plan(user->id);
        ansekai::billing::refresh_limits(ansekai::db::thread_connection(), user->id);
        ansekai::network::homes::push_user(ansekai::db::thread_connection(), user->id);
        ansekai::mail::send_to_user(ansekai::db::thread_connection(), user->id, ansekai::mail::templates::kPlanChanged, {{"plan", ansekai::auth::plan_label(plan)}});

        return {.body = json{{"plan", plan}}.dump()};
    }
} // namespace

/**
 * Get the settings of a module as the panel sees them
 */
json ansekai::games::module_json(const ansekai::games::ModuleConfig &config)
{
    return {{"mode", config.mode},
            {"delivery", config.delivery},
            {"encryption", config.encryption},
            {"keyExchange", config.key_exchange},
            {"sdkAccess", config.sdk_access},
            {"exclusive", config.exclusive},
            {"exclusiveFrom", config.exclusive_from.empty() ? json(nullptr) : json(config.exclusive_from)},
            {"browser", config.browser_modes},
            {"limits", json::parse(config.limits)},
            {"settings", json::parse(config.settings)}};
}

/**
 * Add the routes of /api/games, /api/game and /api/plan
 */
void ansekai::games::add_routes(Router &router)
{
    router.add("GET", "/api/games", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/games", [](const Request &request) { return create(request); }, RouteMode::Blocking);
    router.add("POST", "/api/games/keep", [](const Request &request) { return keep_open(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game", [](const Request &request) { return detail(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/players", [](const Request &request) { return player_list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/module", [](const Request &request) { return change_module(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/delete", [](const Request &request) { return delete_game(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/sdks", [](const Request &request) { return change_sdks(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/limits", [](const Request &request) { return change_limits(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/player/delete", [](const Request &request)
    {
        return player_action(request, [](ansekai::db::Database &database, const std::string &game, const std::string &player, const json &)
        {
            return ansekai::players::delete_player(database, game, player);
        });
    }, RouteMode::Blocking);
    router.add("POST", "/api/game/player/reset-sessions", [](const Request &request)
    {
        return player_action(request, [](ansekai::db::Database &database, const std::string &game, const std::string &player, const json &)
        {
            return ansekai::players::reset_sessions(database, game, player);
        });
    }, RouteMode::Blocking);
    router.add("POST", "/api/game/player/email", [](const Request &request) { return change_player_email(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/player/reset-password", [](const Request &request) { return change_player_password(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/tokens", [](const Request &request) { return change_tokens(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/guest-cleanup", [](const Request &request) { return change_guest_cleanup(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/idle-guests", [](const Request &request) { return idle_guests(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/auth-method", [](const Request &request) { return change_auth_method(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/google-clients", [](const Request &request) { return change_google_clients(request); }, RouteMode::Blocking);
    router.add("POST", "/api/plan", [](const Request &request) { return set_plan(request); }, RouteMode::Blocking);
}
