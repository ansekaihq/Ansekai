#include "anteiku/data/routes.hpp"

#include "anteiku/auth/routes.hpp"
#include "anteiku/data/data.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/games/modules.hpp"
#include "anteiku/players/routes.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <functional>
#include <optional>
#include <string>

/**
 * Usings
 */
using anteiku::data::Access;
using anteiku::data::Entry;
using anteiku::data::Rules;
using anteiku::data::Write;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using anteiku::players::GameAccess;
using anteiku::players::Player;
using anteiku::players::SessionState;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxValueSize = 12 * 1024; // A request has 16 KB, this leaves room for the rest of it
constexpr std::size_t kMaxRules = 200;
constexpr int kMaxValueDepth = 32;

namespace
{
    const char *access_name(Access access)
    {
        return access == Access::Public ? "public" : access == Access::Server ? "server" : "private";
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

    json entry_json(const Entry &entry, Access access)
    {
        return {{"key", entry.key},
                {"value", json::parse(entry.value)},
                {"version", entry.version},
                {"updatedAt", entry.updated_at},
                {"access", access_name(access)}};
    }

    // Postgres refuses a zero character inside JSON, and a very deep value only costs stack
    bool storable(const json &value, int depth = 0)
    {
        if (depth > kMaxValueDepth)
        {
            return false;
        }

        if (value.is_string())
        {
            return !value.get_ref<const std::string &>().contains('\0');
        }

        if (value.is_object())
        {
            for (const auto &[key, item] : value.items())
            {
                if (key.contains('\0') || !storable(item, depth + 1))
                {
                    return false;
                }
            }
        }
        else if (value.is_array())
        {
            for (const json &item : value)
            {
                if (!storable(item, depth + 1))
                {
                    return false;
                }
            }
        }

        return true;
    }

    // Empty version means that the client didn't ask for a check
    bool read_version(const json &params, std::optional<int64_t> &version)
    {
        auto field = params.find("version");

        if (field == params.end() || field->is_null())
        {
            return true;
        }

        if (!field->is_number_integer() || field->get<int64_t>() < 0)
        {
            return false;
        }

        version = field->get<int64_t>();

        return true;
    }

    Response write_answer(Write result, const Entry &entry, Access access)
    {
        switch (result)
        {
        case Write::VersionConflict:
            return error_response(409, "version_conflict");
        case Write::TooManyKeys:
            return error_response(403, "too_many_keys");
        case Write::NotANumber:
            return error_response(409, "not_a_number");
        case Write::Done:
            break;
        }

        return {.body = json{{"entry", entry_json(entry, access)}}.dump()};
    }

    // Reads and writes after the rules, the panel skips these
    Response run_call(const GameAccess &access, const Player &player, std::string_view method, const json &params)
    {
        Rules rules = anteiku::data::parse_rules(access.settings);
        auto &database = anteiku::db::thread_connection();
        std::string other = text_field(params, "playerId");

        if (!other.empty() && !is_uuid(other))
        {
            return error_response(400, "invalid_player");
        }

        const std::string &owner = other.empty() ? player.id : other;
        bool own = owner == player.id;

        if (method == "data.list")
        {
            json entries = json::array();

            for (const Entry &entry : anteiku::data::list_entries(database, access.game_id, owner))
            {
                if (Access rule = rules.access_of(entry.key); own || rule == Access::Public)
                {
                    entries.push_back(entry_json(entry, rule));
                }
            }

            return {.body = json{{"entries", entries}}.dump()};
        }

        std::string key = text_field(params, "key");

        if (!anteiku::data::valid_key(key))
        {
            return error_response(400, "invalid_key_name");
        }

        Access rule = rules.access_of(key);

        if (method == "data.get")
        {
            auto entry = own || rule == Access::Public ? anteiku::data::get_entry(database, access.game_id, owner, key) : std::nullopt;

            // A private key of someone else looks the same as a key that isn't there
            if (!entry)
            {
                return error_response(404, "key_not_found");
            }

            return {.body = json{{"entry", entry_json(*entry, rule)}}.dump()};
        }

        if (!own)
        {
            return error_response(403, "not_your_data");
        }

        if (rule == Access::Server)
        {
            return error_response(403, "read_only_key");
        }

        std::optional<int64_t> version;

        if (!read_version(params, version))
        {
            return error_response(400, "invalid_version");
        }

        Entry entry;

        if (method == "data.set")
        {
            auto value = params.find("value");

            if (value == params.end() || !storable(*value))
            {
                return error_response(400, "invalid_value");
            }

            std::string text = value->dump();

            if (text.size() > kMaxValueSize)
            {
                return error_response(413, "value_too_large");
            }

            return write_answer(anteiku::data::set_entry(database, access.game_id, owner, key, text, version, entry), entry, rule);
        }

        if (method == "data.delete")
        {
            if (!anteiku::data::delete_entry(database, access.game_id, owner, key, version))
            {
                return error_response(version ? 409 : 404, version ? "version_conflict" : "key_not_found");
            }

            return {.body = "{}"};
        }

        if (method == "data.increment")
        {
            auto amount = params.find("by");

            if (amount == params.end() || !amount->is_number())
            {
                return error_response(400, "invalid_amount");
            }

            return write_answer(anteiku::data::increment_entry(database, access.game_id, owner, key, amount->dump(), entry), entry, rule);
        }

        return error_response(404, "unknown_method");
    }

    Response http_call(const Request &request, std::string_view method)
    {
        json params = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !params.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = anteiku::players::request_access(request, "data");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = anteiku::players::check_gate(*access, request.peer); stop.status != 0)
        {
            return anteiku::players::name_protocol(std::move(stop), *access);
        }

        return anteiku::players::name_protocol(anteiku::data::client_call(*access, method, params, anteiku::players::request_token(request)), *access);
    }

    // The panel: the owner of the game sees and changes everything, the rules are for clients
    Response panel_call(const Request &request, const std::function<Response(const std::string &, const std::string &, const Rules &, const json &)> &run)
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

        std::string game = text_field(body, "gameId");
        std::string player = text_field(body, "playerId");
        auto &database = anteiku::db::thread_connection();

        auto detail = is_uuid(game) ? anteiku::games::find_game(database, user->id, game) : std::nullopt;

        if (!detail)
        {
            return error_response(404, "game_not_found");
        }

        if (!is_uuid(player) || database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player, game}).empty())
        {
            return error_response(404, "player_not_found");
        }

        return run(game, player, anteiku::data::parse_rules(detail->data.settings), body);
    }

    Response panel_list(const Request &request)
    {
        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string game = request.query_value("id");
        std::string player = request.query_value("playerId");
        auto &database = anteiku::db::thread_connection();
        auto detail = is_uuid(game) ? anteiku::games::find_game(database, user->id, game) : std::nullopt;

        if (!detail)
        {
            return error_response(404, "game_not_found");
        }

        if (!is_uuid(player) || database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player, game}).empty())
        {
            return error_response(404, "player_not_found");
        }

        Rules rules = anteiku::data::parse_rules(detail->data.settings);
        json entries = json::array();

        for (const Entry &entry : anteiku::data::list_entries(database, game, player))
        {
            entries.push_back(entry_json(entry, rules.access_of(entry.key)));
        }

        return {.body = json{{"entries", entries}}.dump()};
    }

    Response panel_set(const Request &request)
    {
        return panel_call(request, [](const std::string &game, const std::string &player, const Rules &rules, const json &body)
        {
            std::string key = text_field(body, "key");
            auto value = body.find("value");
            std::optional<int64_t> version;

            if (!anteiku::data::valid_key(key))
            {
                return error_response(400, "invalid_key_name");
            }

            if (value == body.end() || !storable(*value) || !read_version(body, version))
            {
                return error_response(400, "invalid_value");
            }

            std::string text = value->dump();

            if (text.size() > kMaxValueSize)
            {
                return error_response(413, "value_too_large");
            }

            Entry entry;

            return write_answer(anteiku::data::set_entry(anteiku::db::thread_connection(), game, player, key, text, version, entry), entry, rules.access_of(key));
        });
    }

    Response panel_delete(const Request &request)
    {
        return panel_call(request, [](const std::string &game, const std::string &player, const Rules &, const json &body)
        {
            if (!anteiku::data::delete_entry(anteiku::db::thread_connection(), game, player, text_field(body, "key"), std::nullopt))
            {
                return error_response(404, "key_not_found");
            }

            return Response{.body = "{}"};
        });
    }

    Response change_rules(const Request &request)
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

        std::string game = text_field(body, "gameId");
        auto keys = body.find("keys");

        if (!anteiku::data::known_access(text_field(body, "defaultAccess")) || keys == body.end() || !keys->is_object() || keys->size() > kMaxRules)
        {
            return error_response(400, "invalid_rules");
        }

        for (const auto &[key, access] : keys->items())
        {
            if (!anteiku::data::valid_key(key) || !access.is_string() || !anteiku::data::known_access(access.get<std::string>()))
            {
                return error_response(400, "invalid_rules");
            }
        }

        json settings = {{"defaultAccess", body["defaultAccess"]}, {"keys", *keys}};

        if (!is_uuid(game) || !anteiku::games::set_module_settings(anteiku::db::thread_connection(), user->id, game, "data", settings.dump()))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }
} // namespace

/**
 * Run a call of a game client
 */
Response anteiku::data::client_call(const GameAccess &access, std::string_view method, const json &params, std::string_view token)
{
    Player player;

    switch (anteiku::players::session_player(anteiku::db::thread_connection(), access.game_id, token, player))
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
 * Add the routes of /api/data and /api/game/data
 */
void anteiku::data::add_routes(Router &router)
{
    auto add = [&router](const char *path, const char *method)
    {
        std::string name = method;

        anteiku::players::add_client_route(router, "POST", path, [name](const Request &request) { return http_call(request, name); });
    };

    add("/api/data/get", "data.get");
    add("/api/data/list", "data.list");
    add("/api/data/set", "data.set");
    add("/api/data/delete", "data.delete");
    add("/api/data/increment", "data.increment");

    router.add("GET", "/api/game/data", [](const Request &request) { return panel_list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/data/set", [](const Request &request) { return panel_set(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/data/delete", [](const Request &request) { return panel_delete(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/data/rules", [](const Request &request) { return change_rules(request); }, RouteMode::Blocking);
}
