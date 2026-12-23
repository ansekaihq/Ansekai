#include "ansekai/auth/deploy_keys.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::auth::User;
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kPrefix = "ansekai_dk_";
constexpr std::size_t kSecretBytes = 24;
constexpr std::size_t kShownSize = kPrefix.size() + 6; // The start of a key the panel shows
constexpr std::size_t kMaxNameSize = 60;
constexpr int kMaxKeys = 20;
constexpr std::array<std::string_view, 4> kScopes = {"read", "write", "publish", "delete"};

namespace
{
    struct Route
    {
        std::string_view method;
        std::string_view path;
        std::string_view scope;
    };

    // Every request a key can make, the rest of the panel stays for a signed in owner
    constexpr std::array<Route, 26> kRoutes = {{
        {"GET", "/api/game/plugins", "read"},
        {"GET", "/api/game/plugin", "read"},
        {"GET", "/api/game/loops", "read"},
        {"GET", "/api/game/loop", "read"},
        {"GET", "/api/game/rooms", "read"},
        {"GET", "/api/game/rooms/cheats", "read"}, // A CI or a tool of the team reads the reports of cheats
        {"GET", "/api/game/room-template", "read"},
        {"GET", "/api/game/worlds", "read"},
        {"GET", "/api/game/world", "read"},
        {"POST", "/api/game/plugins/create", "write"},
        {"POST", "/api/game/plugins/save", "write"},
        {"POST", "/api/game/loops/create", "write"},
        {"POST", "/api/game/loops/save", "write"},
        {"POST", "/api/game/rooms/templates/create", "write"},
        {"POST", "/api/game/rooms/templates/save", "write"},
        {"POST", "/api/worlds/ticket", "write"}, // The exporters of Unity and Godot, the ticket opens only the upload of a world
        {"POST", "/api/game/plugins/publish", "publish"},
        {"POST", "/api/game/plugins/rollback", "publish"},
        {"POST", "/api/game/loops/publish", "publish"},
        {"POST", "/api/game/loops/rollback", "publish"},
        {"POST", "/api/game/rooms/templates/publish", "publish"},
        {"POST", "/api/game/rooms/templates/rollback", "publish"},
        {"POST", "/api/game/plugins/delete", "delete"},
        {"POST", "/api/game/loops/delete", "delete"},
        {"POST", "/api/game/rooms/templates/delete", "delete"},
        {"POST", "/api/game/worlds/delete", "delete"},
    }};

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

    // The key of the Authorization header, empty when it holds none of ours
    std::string bearer(const Request &request)
    {
        std::string_view header = request.header("Authorization");

        if (!header.starts_with("Bearer "))
        {
            return "";
        }

        std::string_view key = header.substr(7);

        return key.starts_with(kPrefix) ? std::string(key) : "";
    }

    // Postgres writes an array as {read,write}
    std::vector<std::string> scopes_of(const std::string &text)
    {
        std::vector<std::string> scopes;
        std::string inner = text.size() >= 2 ? text.substr(1, text.size() - 2) : "";

        for (std::size_t start = 0; start <= inner.size() && !inner.empty();)
        {
            std::size_t end = inner.find(',', start);

            scopes.push_back(inner.substr(start, end == std::string::npos ? std::string::npos : end - start));

            if (end == std::string::npos)
            {
                break;
            }

            start = end + 1;
        }

        return scopes;
    }

    // Known scopes in a fixed order, empty when the list has one we don't know or no scope at all
    std::optional<std::vector<std::string>> read_scopes(const json &body)
    {
        auto field = body.find("scopes");

        if (field == body.end() || !field->is_array())
        {
            return std::nullopt;
        }

        std::vector<std::string> scopes;

        for (const json &item : *field)
        {
            if (!item.is_string() || std::ranges::find(kScopes, item.get<std::string>()) == kScopes.end())
            {
                return std::nullopt;
            }
        }

        for (std::string_view scope : kScopes)
        {
            if (std::ranges::any_of(*field, [scope](const json &item) { return item.get<std::string>() == scope; }))
            {
                scopes.emplace_back(scope);
            }
        }

        return scopes.empty() ? std::nullopt : std::optional(scopes);
    }

    std::string array_text(const std::vector<std::string> &scopes)
    {
        std::string text = "{";

        for (const std::string &scope : scopes)
        {
            text += (text.size() > 1 ? "," : "") + scope;
        }

        return text + "}";
    }

    json key_json(const ansekai::db::Row &row)
    {
        return {{"id", *row[0]}, {"name", *row[1]}, {"prefix", *row[2]}, {"scopes", scopes_of(*row[3])}, {"createdAt", *row[4]}, {"lastUsedAt", row[5] ? json(*row[5]) : json(nullptr)}};
    }

#define ANSEKAI_KEY_COLUMNS                                                                                                                                  \
    "id, name, prefix, scopes::text, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "                                           \
    "to_char(last_used_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

    // Only the owner of the game, signed in on the panel, sees and changes its keys, a key never reaches here
    std::optional<std::string> owned_game(const Request &request, const std::string &game_id, std::string &owner)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !is_uuid(game_id) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id))
        {
            return std::nullopt;
        }

        owner = user->id;

        return game_id;
    }

    // The owner hears about every key, one made by someone in the account shows up in the inbox
    void tell(Database &database, const std::string &owner, const std::string &game, const char *action, const std::string &name, const std::vector<std::string> &scopes)
    {
        auto rows = database.query("SELECT name FROM games WHERE id = $1", {game});

        ansekai::mail::send_to_user(database, owner, ansekai::mail::templates::kSecurityChanged,
                                    {{"game", rows.empty() ? "" : *rows.front()[0]}, {"change", "deploy_key"}, {"action", action}, {"key", name}, {"scopes", scopes}});
    }

    Response list_keys(const Request &request)
    {
        std::string owner;
        auto game = owned_game(request, request.query_value("gameId"), owner);

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        json keys = json::array();

        for (const auto &row : ansekai::db::thread_connection().query("SELECT " ANSEKAI_KEY_COLUMNS " FROM deploy_keys WHERE game_id = $1 ORDER BY created_at", {*game}))
        {
            keys.push_back(key_json(row));
        }

        return {.body = json{{"keys", keys}}.dump()};
    }

    Response create_key(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string owner;
        auto game = owned_game(request, text_field(body, "gameId"), owner);

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        std::string name = text_field(body, "name");
        auto scopes = read_scopes(body);

        if (name.empty() || name.size() > kMaxNameSize)
        {
            return error_response(400, "invalid_name");
        }

        if (!scopes)
        {
            return error_response(400, "invalid_scopes");
        }

        auto &database = ansekai::db::thread_connection();

        ansekai::db::Transaction transaction(database);

        ansekai::db::line_up(database, "deploy_keys:" + *game);

        if (std::stoi(*database.query("SELECT count(*) FROM deploy_keys WHERE game_id = $1", {*game}).front()[0]) >= kMaxKeys)
        {
            return error_response(403, "too_many_keys");
        }

        std::string secret = std::string(kPrefix) + ansekai::auth::random_token(kSecretBytes);
        auto rows = database.query("INSERT INTO deploy_keys (game_id, name, prefix, key_hash, scopes) VALUES ($1, $2, $3, $4, $5::text[]) RETURNING " ANSEKAI_KEY_COLUMNS,
                                   {*game, name, secret.substr(0, kShownSize), ansekai::auth::sha256_hex(secret), array_text(*scopes)});

        transaction.commit();
        tell(database, owner, *game, "created", name, *scopes);

        // The only time the key leaves the server, only its hash stays
        return {.status = 201, .body = json{{"key", key_json(rows.front())}, {"secret", secret}}.dump()};
    }

    Response change_scopes(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string owner;
        auto game = owned_game(request, text_field(body, "gameId"), owner);
        auto scopes = read_scopes(body);
        std::string key = text_field(body, "keyId");

        if (!game || !is_uuid(key))
        {
            return error_response(404, "key_not_found");
        }

        if (!scopes)
        {
            return error_response(400, "invalid_scopes");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("UPDATE deploy_keys SET scopes = $3::text[] WHERE id = $1 AND game_id = $2 RETURNING " ANSEKAI_KEY_COLUMNS, {key, *game, array_text(*scopes)});

        if (rows.empty())
        {
            return error_response(404, "key_not_found");
        }

        tell(database, owner, *game, "scopes", *rows.front()[1], *scopes);

        return {.body = json{{"key", key_json(rows.front())}}.dump()};
    }

    Response delete_key(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string owner;
        auto game = owned_game(request, text_field(body, "gameId"), owner);
        std::string key = text_field(body, "keyId");

        if (!game || !is_uuid(key))
        {
            return error_response(404, "key_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("DELETE FROM deploy_keys WHERE id = $1 AND game_id = $2 RETURNING name, scopes::text", {key, *game});

        if (rows.empty())
        {
            return error_response(404, "key_not_found");
        }

        tell(database, owner, *game, "deleted", *rows.front()[0], scopes_of(*rows.front()[1]));

        return {.body = "{}"};
    }

    // A tool checks its key before it does anything: which game, which key, what it may do
    Response whoami(const Request &request)
    {
        std::string secret = bearer(request);
        auto rows = secret.empty() ? ansekai::db::Rows{}
                                   : ansekai::db::thread_connection().query("SELECT k.game_id, g.name, k.name, k.scopes::text FROM deploy_keys k JOIN games g ON g.id = k.game_id "
                                                                            "WHERE k.key_hash = $1 AND g.deleted_at IS NULL",
                                                                            {ansekai::auth::sha256_hex(secret)});

        if (rows.empty())
        {
            return error_response(401, "invalid_deploy_key");
        }

        const auto &row = rows.front();

        return {.body = json{{"gameId", *row[0]}, {"game", *row[1]}, {"key", *row[2]}, {"scopes", scopes_of(*row[3])}}.dump()};
    }
} // namespace

/**
 * The owner of the game of a deploy key, for a request the key may make
 */
std::optional<User> ansekai::auth::deploy_user(const Request &request)
{
    // The keys live on the main, it signs what reaches a node like it does for the panel
    if (ansekai::site::settings()->role == "node")
    {
        return std::nullopt;
    }

    std::string secret = bearer(request);
    auto route = std::ranges::find_if(kRoutes, [&request](const Route &item) { return item.method == request.method && item.path == request.path; });
    std::string game = ansekai::network::homes::request_game(request);

    if (secret.empty() || route == kRoutes.end() || !is_uuid(game))
    {
        return std::nullopt;
    }

    auto &database = ansekai::db::thread_connection();
    auto rows = database.query("SELECT k.id, k.scopes::text, g.owner_id FROM deploy_keys k JOIN games g ON g.id = k.game_id "
                               "WHERE k.key_hash = $1 AND k.game_id = $2 AND g.deleted_at IS NULL",
                               {sha256_hex(secret), game});

    if (rows.empty())
    {
        return std::nullopt;
    }

    auto scopes = scopes_of(*rows.front()[1]);

    if (std::ranges::find(scopes, route->scope) == scopes.end())
    {
        return std::nullopt;
    }

    auto owner = find_user(database, *rows.front()[2]);

    if (!owner || owner->hold == "banned")
    {
        return std::nullopt;
    }

    // Once a minute is enough to tell a key that is still used from one that can go
    database.query("UPDATE deploy_keys SET last_used_at = now() WHERE id = $1 AND (last_used_at IS NULL OR last_used_at < now() - interval '1 minute')", {*rows.front()[0]});

    return owner;
}

/**
 * Add the routes of deploy keys
 */
void ansekai::auth::add_deploy_key_routes(Router &router)
{
    router.add("GET", "/api/deploy-keys", [](const Request &request) { return list_keys(request); }, RouteMode::Blocking);
    router.add("POST", "/api/deploy-keys/create", [](const Request &request) { return create_key(request); }, RouteMode::Blocking);
    router.add("POST", "/api/deploy-keys/scopes", [](const Request &request) { return change_scopes(request); }, RouteMode::Blocking);
    router.add("POST", "/api/deploy-keys/delete", [](const Request &request) { return delete_key(request); }, RouteMode::Blocking);
    router.add("GET", "/api/deploy/whoami", [](const Request &request) { return whoami(request); }, RouteMode::Blocking);
}
