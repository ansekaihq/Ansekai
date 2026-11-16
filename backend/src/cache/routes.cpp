#include "ansekai/cache/routes.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <chrono>
#include <cmath>
#include <format>
#include <optional>
#include <string>

/**
 * Usings
 */
using ansekai::cache::Entry;
using ansekai::cache::Key;
using ansekai::cache::Owner;
using ansekai::cache::Result;
using ansekai::cache::Tier;
using ansekai::cache::Write;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::players::GameAccess;
using ansekai::players::Player;
using ansekai::players::SessionState;
using json = nlohmann::json;

namespace
{
    // The limit a game set for itself on disk, empty when it takes all of its plan
    std::optional<int64_t> game_disk_limit(ansekai::db::Database &database, const std::string &game_id)
    {
        json settings = json::parse(ansekai::games::find_module(database, game_id, "cache").settings, nullptr, false);
        auto limit = settings.is_object() ? settings.find("maxDisk") : settings.end();

        if (!settings.is_object() || limit == settings.end() || !limit->is_number_integer())
        {
            return std::nullopt;
        }

        return limit->get<int64_t>();
    }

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

    json entry_json(const Entry &entry)
    {
        return {{"key", entry.key},
                {"value", json::parse(entry.value)},
                {"tier", ansekai::cache::tier_name(entry.tier)},
                {"expiresAt", ansekai::cache::expiry_json(entry.expires_at)}};
    }

    Response result_answer(Result result, const Entry &entry)
    {
        switch (result)
        {
        case Result::Exists:
            return error_response(409, "key_exists");
        case Result::NotANumber:
            return error_response(409, "not_a_number");
        case Result::Full:
            return error_response(403, "cache_full");
        case Result::Failed:
            return error_response(503, "cache_unavailable");
        case Result::Done:
            break;
        }

        return {.body = json{{"entry", entry_json(entry)}}.dump()};
    }

    // The tier and the end of a write, false when one of them is wrong
    bool read_write(const json &params, Write &write)
    {
        auto tier = params.find("tier");
        auto ttl = params.find("ttl");
        auto only_new = params.find("onlyIfAbsent");

        if (tier != params.end() && !tier->is_null())
        {
            auto named = tier->is_string() ? ansekai::cache::tier_named(tier->get<std::string>()) : std::nullopt;

            if (!named)
            {
                return false;
            }

            write.tier = *named;
        }

        if (ttl != params.end() && !ttl->is_null())
        {
            if (!ttl->is_number_integer() || ttl->get<int64_t>() < 0 || ttl->get<int64_t>() > ansekai::cache::kMaxTtlSeconds)
            {
                return false;
            }

            write.ttl_seconds = ttl->get<int64_t>();
        }

        if (only_new != params.end() && !only_new->is_null())
        {
            if (!only_new->is_boolean())
            {
                return false;
            }

            write.only_new = only_new->get<bool>();
        }

        return true;
    }

    Response run_call(const GameAccess &access, const Player &player, std::string_view method, const json &params)
    {
        std::string name = text_field(params, "key");

        if (!ansekai::data::valid_key(name))
        {
            return error_response(400, "invalid_key_name");
        }

        auto shared = params.find("shared");
        bool game_key = shared != params.end() && shared->is_boolean() && shared->get<bool>();

        // Keys of the whole game belong to server side code, a client only reads them
        Key key = {access.game_id, game_key ? "" : player.id, name};

        if (method == "cache.get")
        {
            auto entry = ansekai::cache::get(key);

            if (!entry)
            {
                return error_response(404, "key_not_found");
            }

            ansekai::usage::meter().add_read(access.game_id, static_cast<int64_t>(entry->value.size()));

            return {.body = json{{"entry", entry_json(*entry)}}.dump()};
        }

        if (game_key)
        {
            return error_response(403, "read_only_key");
        }

        if (method == "cache.delete")
        {
            if (!ansekai::cache::remove(key))
            {
                return error_response(404, "key_not_found");
            }

            return {.body = "{}"};
        }

        Write write;

        if (!read_write(params, write))
        {
            return error_response(400, "invalid_options");
        }

        Entry entry;
        auto &database = ansekai::db::thread_connection();

        if (method == "cache.set")
        {
            auto value = params.find("value");

            if (value == params.end() || !ansekai::data::storable(*value))
            {
                return error_response(400, "invalid_value");
            }

            write.value = value->dump();

            if (write.value.size() > ansekai::cache::kMaxValueSize)
            {
                return error_response(413, "value_too_large");
            }

            ansekai::usage::meter().add_write(access.game_id, static_cast<int64_t>(write.value.size()));

            return result_answer(ansekai::cache::set(ansekai::cache::owner_of(database, access.game_id, write.tier), key, write, entry), entry);
        }

        if (method == "cache.increment")
        {
            auto amount = params.find("by");

            if (amount != params.end() && (!amount->is_number() || !std::isfinite(amount->get<double>())))
            {
                return error_response(400, "invalid_amount");
            }

            double by = amount != params.end() ? amount->get<double>() : 1;

            // A key on disk stays there, so the room of the disk is asked for every increment
            return result_answer(ansekai::cache::increment(ansekai::cache::owner_of(database, access.game_id, Tier::Disk), key, by, write, entry), entry);
        }

        return error_response(404, "unknown_method");
    }

    Response http_call(const Request &request, std::string_view method)
    {
        json params = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !params.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = ansekai::players::request_access(request, "cache");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = ansekai::players::check_gate(*access, request.peer); stop.status != 0)
        {
            return ansekai::players::name_protocol(std::move(stop), *access);
        }

        return ansekai::players::name_protocol(ansekai::cache::client_call(*access, method, params, ansekai::players::request_token(request)), *access);
    }

    // The panel sees how much a game keeps, keys come and go too fast to list
    Response panel_usage(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string game = request.query_value("id");

        if (!is_uuid(game) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game))
        {
            return error_response(404, "game_not_found");
        }

        auto plan = ansekai::auth::find_plan(user->plan);
        auto usage = ansekai::cache::game_usage(game);
        auto own = game_disk_limit(ansekai::db::thread_connection(), game);

        return {.body = json{{"memory", usage.memory},
                             {"disk", usage.disk},
                             {"keys", usage.keys},
                             {"accountDisk", ansekai::cache::disk_bytes(user->id)},
                             {"memoryLimit", plan->cache_memory},
                             {"diskLimit", plan->cache_disk},
                             {"gameDiskLimit", own ? std::min(*own, plan->cache_disk) : plan->cache_disk},
                             {"ownDiskLimit", own.has_value()}}
                            .dump()};
    }

    // The game takes less of the disk than its plan allows, a smaller limit drops its oldest keys there at once
    // Null gives it all of the plan again
    Response panel_settings(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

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
        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(game) || !ansekai::games::find_game(database, user->id, game))
        {
            return error_response(404, "game_not_found");
        }

        auto plan = ansekai::auth::find_plan(user->plan);
        auto limit = body.find("maxDisk");
        json settings = json::object();

        if (limit != body.end() && !limit->is_null())
        {
            if (!limit->is_number_integer() || limit->get<int64_t>() < 0 || limit->get<int64_t>() > plan->cache_disk)
            {
                return error_response(400, "invalid_limit");
            }

            settings["maxDisk"] = limit->get<int64_t>();
        }

        if (!ansekai::games::set_module_settings(database, user->id, game, "cache", settings.dump()))
        {
            return error_response(404, "game_not_found");
        }

        if (settings.contains("maxDisk"))
        {
            ansekai::cache::shrink_game(game, settings["maxDisk"].get<int64_t>());
        }

        return {.body = json{{"maxDisk", settings.contains("maxDisk") ? settings["maxDisk"] : json(nullptr)}}.dump()};
    }

    Response panel_clear(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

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

        if (!is_uuid(game) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game))
        {
            return error_response(404, "game_not_found");
        }

        ansekai::cache::drop_game(game);

        return {.body = "{}"};
    }
} // namespace

/**
 * The account of a game and what its plan gives the cache
 */
Owner ansekai::cache::owner_of(db::Database &database, const std::string &game_id, Tier tier)
{
    const auto row = database.query("SELECT u.id, u.plan, u.storage_bytes + u.file_bytes FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id}).front();
    auto plan = ansekai::auth::find_plan(*row[1]);
    Owner owner = {*row[0], plan->cache_memory, plan->cache_disk, 0};

    // Player Data, the Realtime Database and files come first, the cache on disk takes what they leave
    if (tier == Tier::Disk)
    {
        owner.disk_room = ansekai::usage::account_limit(database, owner.account, *row[1]) - std::stoll(*row[2]);

        if (auto own = game_disk_limit(database, game_id))
        {
            owner.game_disk = std::min(*own, owner.disk);
        }
    }

    return owner;
}

/**
 * Turn the end of a key into text
 */
json ansekai::cache::expiry_json(int64_t expires_at)
{
    if (expires_at == 0)
    {
        return nullptr;
    }

    auto time = std::chrono::sys_time<std::chrono::milliseconds>(std::chrono::milliseconds(expires_at));

    return std::format("{:%FT%T}Z", std::chrono::floor<std::chrono::seconds>(time));
}

/**
 * Run a call of a game client
 */
Response ansekai::cache::client_call(const GameAccess &access, std::string_view method, const json &params, std::string_view token)
{
    Player player;

    switch (ansekai::players::session_player(ansekai::db::thread_connection(), access.game_id, token, player))
    {
    case SessionState::Missing:
        return error_response(401, "not_signed_in");
    case SessionState::Expired:
        return error_response(401, "token_expired");
    case SessionState::Active:
        break;
    }

    return run_call(access, player, method, params);
}

/**
 * Add the routes of /api/cache and /api/game/cache
 */
void ansekai::cache::add_routes(Router &router)
{
    auto add = [&router](const char *path, const char *method)
    {
        std::string name = method;

        ansekai::players::add_client_route(router, "POST", path, [name](const Request &request) { return http_call(request, name); });
    };

    add("/api/cache/get", "cache.get");
    add("/api/cache/set", "cache.set");
    add("/api/cache/delete", "cache.delete");
    add("/api/cache/increment", "cache.increment");

    router.add("GET", "/api/game/cache", [](const Request &request) { return panel_usage(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/cache/clear", [](const Request &request) { return panel_clear(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/cache/settings", [](const Request &request) { return panel_settings(request); }, RouteMode::Blocking);
}
