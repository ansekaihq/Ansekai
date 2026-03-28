#include "anteiku/games/routes.hpp"

#include "anteiku/auth/plans.hpp"
#include "anteiku/auth/routes.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/games/games.hpp"
#include "anteiku/games/modules.hpp"
#include "anteiku/limits/limits.hpp"
#include "anteiku/players/tokens.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <string>

/**
 * Usings
 */
using anteiku::games::ChangePlan;
using anteiku::games::CreateGame;
using anteiku::games::Game;
using anteiku::games::GameDetail;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxNameSize = 60;
constexpr int kMaxTokenDays = 3650;

namespace
{
    json game_json(const Game &game)
    {
        return {{"id", game.id}, {"name", game.name}, {"genre", game.genre}, {"createdAt", game.created_at}};
    }

    // A bad id can't reach the database, it would fail as a wrong type there
    bool is_uuid(std::string_view text)
    {
        if (text.size() != 36)
        {
            return false;
        }

        for (std::size_t index = 0; index < text.size(); index++)
        {
            bool dash = index == 8 || index == 13 || index == 18 || index == 23;

            if (dash ? text[index] != '-' : !std::isxdigit(static_cast<unsigned char>(text[index])))
            {
                return false;
            }
        }

        return true;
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
        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        json games = json::array();

        for (const Game &game : anteiku::games::list_games(anteiku::db::thread_connection(), user->id))
        {
            games.push_back(game_json(game));
        }

        return {.body = json{{"games", games}}.dump()};
    }

    Response create(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string name = clean_name(text_field(body, "name"));
        std::string genre = text_field(body, "genre");

        if (name.empty() || name.size() > kMaxNameSize)
        {
            return error_response(400, "invalid_name");
        }

        if (!anteiku::games::known_genre(genre))
        {
            return error_response(400, "invalid_genre");
        }

        Game game;

        switch (anteiku::games::create_game(anteiku::db::thread_connection(), user->id, name, genre, game))
        {
        case CreateGame::NameTaken:
            return error_response(409, "name_taken");
        case CreateGame::LimitReached:
            return error_response(403, "game_limit");
        case CreateGame::Done:
            break;
        }

        return {.status = 201, .body = json{{"game", game_json(game)}}.dump()};
    }

    Response detail(const Request &request)
    {
        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = request.query_value("id");
        auto game = is_uuid(id) ? anteiku::games::find_game(anteiku::db::thread_connection(), user->id, id) : std::nullopt;

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        json body = {{"id", game->id},
                     {"name", game->name},
                     {"genre", game->genre},
                     {"createdAt", game->created_at},
                     {"apiKey", game->api_key},
                     {"modules", {{"auth", {{"mode", game->auth_mode}, {"delivery", game->auth_delivery}, {"encryption", game->auth_encryption}, {"keyExchange", game->auth_key_exchange}, {"limits", json::parse(game->auth_limits)}, {"token", {{"type", game->token_type}, {"days", game->token_days}, {"publicKey", game->token_public_key}}}}}}},
                     {"authMethods", {{"emailPassword", game->email_password}}}};

        return {.body = json{{"game", body}}.dump()};
    }

    Response change_module(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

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

        if (!anteiku::games::known_module(module))
        {
            return error_response(400, "invalid_module");
        }

        if (!anteiku::games::known_mode(mode))
        {
            return error_response(400, "invalid_mode");
        }

        if (!anteiku::games::allowed_delivery(module, delivery))
        {
            return error_response(400, "invalid_delivery");
        }

        if (!anteiku::games::known_encryption(encryption))
        {
            return error_response(400, "invalid_encryption");
        }

        if (!anteiku::games::known_key_exchange(key_exchange))
        {
            return error_response(400, "invalid_key_exchange");
        }

        if (!is_uuid(id) || !anteiku::games::set_module(anteiku::db::thread_connection(), user->id, id, module, mode, delivery, encryption, key_exchange))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }

    Response change_limits(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        std::string module = text_field(body, "module");
        auto limits = body.find("limits");

        if (!anteiku::games::known_module(module))
        {
            return error_response(400, "invalid_module");
        }

        if (limits == body.end() || !anteiku::limits::parse_policy(*limits))
        {
            return error_response(400, "invalid_limits");
        }

        if (!is_uuid(id) || !anteiku::games::set_module_limits(anteiku::db::thread_connection(), user->id, id, module, limits->dump()))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }

    Response change_tokens(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        std::string type = text_field(body, "type");
        auto days = body.find("days");

        if (!anteiku::players::known_token_type(type) || days == body.end() || !days->is_number_integer() || *days < 1 || *days > kMaxTokenDays)
        {
            return error_response(400, "invalid_token_settings");
        }

        if (!is_uuid(id) || !anteiku::games::set_token_settings(anteiku::db::thread_connection(), user->id, id, type, days->get<int>()))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }

    Response change_auth_method(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = text_field(body, "gameId");
        std::string method = text_field(body, "method");
        auto enabled = body.find("enabled");

        if (!anteiku::games::known_auth_method(method) || enabled == body.end() || !enabled->is_boolean())
        {
            return error_response(400, "invalid_method");
        }

        if (!is_uuid(id) || !anteiku::games::set_auth_method(anteiku::db::thread_connection(), user->id, id, method, enabled->get<bool>()))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }

    Response set_plan(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string plan = text_field(body, "plan");

        if (!anteiku::auth::find_plan(plan))
        {
            return error_response(400, "invalid_plan");
        }

        if (anteiku::games::change_plan(anteiku::db::thread_connection(), user->id, plan) == ChangePlan::TooManyGames)
        {
            return error_response(409, "too_many_games");
        }

        return {.body = json{{"plan", plan}}.dump()};
    }
} // namespace

/**
 * Add the routes of /api/games, /api/game and /api/plan
 */
void anteiku::games::add_routes(Router &router)
{
    router.add("GET", "/api/games", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/games", [](const Request &request) { return create(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game", [](const Request &request) { return detail(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/module", [](const Request &request) { return change_module(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/limits", [](const Request &request) { return change_limits(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/tokens", [](const Request &request) { return change_tokens(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/auth-method", [](const Request &request) { return change_auth_method(request); }, RouteMode::Blocking);
    router.add("POST", "/api/plan", [](const Request &request) { return set_plan(request); }, RouteMode::Blocking);
}
