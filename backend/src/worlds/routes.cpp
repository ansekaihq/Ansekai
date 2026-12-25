#include "ansekai/worlds/worlds.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/crashes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/http/stream.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/storage/storage.hpp"
#include "ansekai/worlds/shapes.hpp"

#include <openssl/evp.h>

#include <tsunagi/core/loop.hpp>

#include <cctype>
#include <charconv>
#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <string>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Exchange;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::http::StreamContext;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxNameSize = 64;
constexpr std::size_t kMaxPanelFile = 512 * 1024; // A world the editor of the panel saves, primitives only
constexpr int kMaxUploads = 4; // At once on a server and one of a game, each holds its file in memory until it is checked
constexpr ansekai::limits::Rule kUploadsOfGame{ansekai::limits::Scope::AnyIp, 3600, 120, 0}; // Checking a file takes a processor for a while
constexpr std::chrono::minutes kUploadTicket(10);
constexpr std::string_view kUploadPurpose = "world_upload";

namespace
{
    // The games whose uploads are on their way
    std::mutex uploads_mutex;
    std::set<std::string> uploads;

    bool begin_upload(const std::string &game_id)
    {
        std::scoped_lock lock(uploads_mutex);

        return uploads.size() < kMaxUploads && uploads.insert(game_id).second;
    }

    void end_upload(const std::string &game_id)
    {
        std::scoped_lock lock(uploads_mutex);

        uploads.erase(game_id);
    }

    struct Uploader
    {
        std::string user;
        std::string game;
    };

    // A game of this server gets a ticket of this server, a server without a network has no key of the main to sign one with
    // The key lives as long as the process, a ticket only lives ten minutes
    const std::string &local_key()
    {
        static const std::string key = ansekai::auth::random_token(32);

        return key;
    }

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string local_ticket(const std::string &user_id, const std::string &game_id)
    {
        std::string text = "world." + user_id + "." + game_id + "." + std::to_string(now_seconds() + std::chrono::seconds(kUploadTicket).count());

        return text + "." + ansekai::auth::hmac_sha256_hex(local_key(), text);
    }

    std::optional<Uploader> read_local_ticket(std::string_view ticket)
    {
        std::size_t last = ticket.rfind('.');

        if (!ticket.starts_with("world.") || last == std::string_view::npos ||
            !ansekai::auth::same_text(ticket.substr(last + 1), ansekai::auth::hmac_sha256_hex(local_key(), ticket.substr(0, last))))
        {
            return std::nullopt;
        }

        // world.<user>.<game>.<until>
        std::string_view rest = ticket.substr(6, last - 6);
        std::size_t first = rest.find('.');
        std::size_t second = first == std::string_view::npos ? first : rest.find('.', first + 1);

        if (second == std::string_view::npos)
        {
            return std::nullopt;
        }

        int64_t until = 0;
        std::string_view when = rest.substr(second + 1);

        if (std::from_chars(when.data(), when.data() + when.size(), until).ec != std::errc{} || until < now_seconds())
        {
            return std::nullopt;
        }

        return Uploader{std::string(rest.substr(0, first)), std::string(rest.substr(first + 1, second - first - 1))};
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // A name like those of templates: letters, digits, spaces, dashes and underscores
    bool valid_name(std::string_view name)
    {
        if (name.empty() || name.size() > kMaxNameSize || name.front() == ' ' || name.back() == ' ')
        {
            return false;
        }

        return std::ranges::all_of(name, [](char letter)
        {
            auto byte = static_cast<unsigned char>(letter);
            return std::isalnum(byte) || letter == ' ' || letter == '-' || letter == '_' || letter == '.';
        });
    }

    bool known_engine(std::string_view engine)
    {
        return engine == "unity" || engine == "godot";
    }

    // The owner reaches the worlds of its game, on the server where the game lives
    std::optional<std::string> panel_game(const Request &request, const std::string &game_id)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !is_uuid(game_id) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id))
        {
            return std::nullopt;
        }

        // The names of files are made of it, a game has one name there
        return ansekai::db::id(game_id);
    }

    json world_json(const Row &row)
    {
        // id, name, engine, version, updated_at, size, bodies, triangles
        json world = {{"id", *row[0]},
                      {"name", *row[1]},
                      {"engine", *row[2]},
                      {"locked", *row[2] != "panel"},
                      {"version", std::stoi(*row[3])},
                      {"updatedAt", *row[4]},
                      {"size", row[5] ? json(std::stoll(*row[5])) : json(nullptr)},
                      {"bodies", row[6] ? json(std::stoi(*row[6])) : json(nullptr)},
                      {"triangles", row[7] ? json(std::stoll(*row[7])) : json(nullptr)}};

        return world;
    }

    constexpr const char *kWorldColumns = "w.id, w.name, w.engine, w.version, to_char(w.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                                          "v.size, v.bodies, v.triangles";

    std::string world_query(std::string_view where)
    {
        return std::string("SELECT ") + kWorldColumns + " FROM worlds w LEFT JOIN world_versions v ON v.world_id = w.id AND v.version = w.version WHERE " +
               std::string(where);
    }

    Response list_worlds(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        json worlds = json::array();

        for (const Row &row : database.query(world_query("w.game_id = $1 ORDER BY lower(w.name)"), {*game}))
        {
            worlds.push_back(world_json(row));
        }

        auto bytes = database.query("SELECT COALESCE(sum(size), 0) FROM (SELECT DISTINCT hash, size FROM world_versions WHERE game_id = $1) files", {*game});

        return {.body = json{{"worlds", worlds},
                             {"bytes", std::stoll(*bytes.front()[0])},
                             {"limits", {{"worlds", ansekai::worlds::kMaxWorlds}, {"bytes", ansekai::worlds::kMaxGameBytes}, {"fileSize", ansekai::worlds::kMaxFileSize}}}}
                            .dump()};
    }

    Response world_detail(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));
        std::string world_id = request.query_value("worldId");

        if (!game || !is_uuid(world_id))
        {
            return error_response(404, "world_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query(world_query("w.id = $1 AND w.game_id = $2"), {world_id, *game});

        if (rows.empty())
        {
            return error_response(404, "world_not_found");
        }

        json versions = json::array();

        for (const Row &row : database.query("SELECT version, size, bodies, triangles, source::text, hash, "
                                             "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM world_versions "
                                             "WHERE world_id = $1 ORDER BY version DESC",
                                             {world_id}))
        {
            versions.push_back({{"version", std::stoi(*row[0])},
                                {"size", std::stoll(*row[1])},
                                {"bodies", std::stoi(*row[2])},
                                {"triangles", std::stoll(*row[3])},
                                {"source", json::parse(*row[4])},
                                {"hash", *row[5]},
                                {"createdAt", *row[6]}});
        }

        json world = world_json(rows.front());
        json templates = json::array();

        // The templates that name it, with the version the live one opens with
        for (const Row &row : database.query("SELECT t.id, t.name, v.world_version FROM room_templates t "
                                             "LEFT JOIN room_template_versions v ON v.template_id = t.id AND v.version = t.live_version AND v.world_id = t.world_id "
                                             "WHERE t.world_id = $1 ORDER BY lower(t.name)",
                                             {world_id}))
        {
            templates.push_back({{"id", *row[0]}, {"name", *row[1]}, {"liveVersion", row[2] ? json(std::stoi(*row[2])) : json(nullptr)}});
        }

        world["versions"] = versions;
        world["templates"] = templates;

        return {.body = json{{"world", world}}.dump()};
    }

    // The bytes of a version for the panel to draw, a big one comes straight from the home of the game with a ticket of the panel
    Response world_file(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));
        std::string world_id = request.query_value("worldId");
        std::string version = request.query_value("version");

        if (!game || !is_uuid(world_id) || version.empty() || version.size() > 9 || !std::ranges::all_of(version, [](char digit) { return std::isdigit(static_cast<unsigned char>(digit)); }))
        {
            return error_response(404, "world_not_found");
        }

        auto rows = ansekai::db::thread_connection().query("SELECT v.hash FROM world_versions v JOIN worlds w ON w.id = v.world_id "
                                                           "WHERE v.world_id = $1 AND w.game_id = $2 AND v.version = $3",
                                                           {world_id, *game, version});
        auto bytes = rows.empty() ? std::nullopt : ansekai::storage::get_object(ansekai::worlds::object_name(*game, *rows.front()[0]), ansekai::worlds::kMaxFileSize);

        if (!bytes)
        {
            return error_response(404, "world_not_found");
        }

        return {.content_type = "application/octet-stream", .body = std::move(*bytes), .headers = {{"Cache-Control", "private, max-age=31536000, immutable"}}};
    }

    Response create_world(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        auto game = body.is_object() ? panel_game(request, text_field(body, "gameId")) : std::nullopt;
        std::string name = body.is_object() ? text_field(body, "name") : "";

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        if (!valid_name(name))
        {
            return error_response(400, "invalid_name");
        }

        auto &database = ansekai::db::thread_connection();
        Transaction transaction(database);

        database.query("SELECT 1 FROM games WHERE id = $1 FOR UPDATE", {*game});

        if (std::stoi(*database.query("SELECT count(*) FROM worlds WHERE game_id = $1", {*game}).front()[0]) >= ansekai::worlds::kMaxWorlds)
        {
            return error_response(409, "too_many_worlds");
        }

        auto rows = database.query("INSERT INTO worlds (game_id, name, engine) VALUES ($1, $2, 'panel') ON CONFLICT (game_id, name) DO NOTHING RETURNING id", {*game, name});

        if (rows.empty())
        {
            return error_response(409, "name_taken");
        }

        transaction.commit();

        auto created = database.query(world_query("w.id = $1"), {*rows.front()[0]});

        return {.status = 201, .body = json{{"world", world_json(created.front())}}.dump()};
    }

    Response rename_world(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        auto game = body.is_object() ? panel_game(request, text_field(body, "gameId")) : std::nullopt;
        std::string world_id = body.is_object() ? text_field(body, "worldId") : "";
        std::string name = body.is_object() ? text_field(body, "name") : "";

        if (!game || !is_uuid(world_id))
        {
            return error_response(404, "world_not_found");
        }

        if (!valid_name(name))
        {
            return error_response(400, "invalid_name");
        }

        auto &database = ansekai::db::thread_connection();

        // An export finds its world by the name, a new name makes the next export a new world
        if (!database.query("SELECT 1 FROM worlds WHERE game_id = $1 AND name = $2 AND id <> $3", {*game, name, world_id}).empty())
        {
            return error_response(409, "name_taken");
        }

        if (database.query("UPDATE worlds SET name = $3, updated_at = now() WHERE id = $1 AND game_id = $2 RETURNING id", {world_id, *game, name}).empty())
        {
            return error_response(404, "world_not_found");
        }

        return {.body = "{}"};
    }

    Response delete_world(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        auto game = body.is_object() ? panel_game(request, text_field(body, "gameId")) : std::nullopt;
        std::string world_id = body.is_object() ? text_field(body, "worldId") : "";

        if (!game || !is_uuid(world_id))
        {
            return error_response(404, "world_not_found");
        }

        auto &database = ansekai::db::thread_connection();

        // A template that names it, or whose live version opens with it, would have no world for its rooms
        auto using_it = database.query("SELECT t.name FROM room_templates t WHERE t.game_id = $2 AND (t.world_id = $1 OR EXISTS (SELECT 1 FROM room_template_versions v "
                                       "WHERE v.template_id = t.id AND v.version = t.live_version AND v.world_id = $1)) ORDER BY lower(t.name)",
                                       {world_id, *game});

        if (!using_it.empty())
        {
            json names = json::array();

            for (const Row &row : using_it)
            {
                names.push_back(*row[0]);
            }

            return {.status = 409, .body = json{{"error", "world_in_use"}, {"templates", names}}.dump()};
        }

        // The versions go with it, the last one to use a file sends it to the trash
        if (database.query("DELETE FROM worlds WHERE id = $1 AND game_id = $2 RETURNING id", {world_id, *game}).empty())
        {
            return error_response(404, "world_not_found");
        }

        return {.body = "{}"};
    }

    // An exporter asks the main where to send a file: the home of the game, with a ticket that opens only the upload of a world of this game
    // A ticket of the panel would open every route of the game on its home, a deploy key that may only write worlds must not get one
    Response upload_ticket(const Request &request)
    {
        auto settings = ansekai::site::settings();

        if (settings->role == "node")
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string named = body.is_object() ? text_field(body, "gameId") : "";
        std::string game = ansekai::db::id(named);
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto rows = is_uuid(named) ? ansekai::db::thread_connection().query("SELECT home, state FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {game, user->id})
                                  : ansekai::db::Rows{};

        if (rows.empty())
        {
            return error_response(404, "game_not_found");
        }

        if (auto stopped = ansekai::games::refuse_stopped(ansekai::db::thread_connection(), game))
        {
            return *stopped;
        }

        std::string home = rows.front()[0]->empty() ? settings->node_name : *rows.front()[0];
        bool here = home == settings->node_name;

        if (!here && (*rows.front()[1] == "pending" || ansekai::network::homes::down(home)))
        {
            return error_response(503, "node_down");
        }

        return {.body = json{{"url", here ? "" : ansekai::network::url_of(home)},
                             {"ticket", here ? local_ticket(user->id, game) : ansekai::network::homes::member_ticket(kUploadPurpose, user->id, game, home, kUploadTicket)},
                             {"maxSize", ansekai::worlds::kMaxFileSize}}
                            .dump()};
    }

    // The row of a version whose bytes are in the store, the lock of the game puts the uploads of its worlds in one line
    Response add_version(Database &database, const std::string &game_id, const std::string &name, const std::string &engine, const std::string &object, const std::string &hash,
                         std::size_t size, const ansekai::worlds::World &world)
    {
        Transaction transaction(database);

        database.query("SELECT 1 FROM games WHERE id = $1 FOR UPDATE", {game_id});

        auto rows = database.query("SELECT id, engine, version FROM worlds WHERE game_id = $1 AND name = $2", {game_id, name});
        std::string world_id;
        int version = 1;

        // The panel saves only a world it made, the world must be there
        if (engine == "panel" && (rows.empty() || *rows.front()[1] != "panel"))
        {
            return error_response(409, "world_locked");
        }

        if (rows.empty())
        {
            if (std::stoi(*database.query("SELECT count(*) FROM worlds WHERE game_id = $1", {game_id}).front()[0]) >= ansekai::worlds::kMaxWorlds)
            {
                return error_response(409, "too_many_worlds");
            }

            world_id = *database.query("INSERT INTO worlds (game_id, name, engine) VALUES ($1, $2, $3) RETURNING id", {game_id, name, engine}).front()[0];
        }
        else
        {
            // A world made in the panel is edited there, an export never writes over it
            if (*rows.front()[1] == "panel" && engine != "panel")
            {
                return error_response(409, "world_of_the_panel");
            }

            world_id = *rows.front()[0];
            version = std::stoi(*rows.front()[2]) + 1;

            // The same bytes again are the version there is
            auto newest = database.query("SELECT hash FROM world_versions WHERE world_id = $1 AND version = $2", {world_id, *rows.front()[2]});

            if (!newest.empty() && *newest.front()[0] == hash)
            {
                database.query("DELETE FROM storage_trash WHERE object = $1 AND EXISTS (SELECT 1 FROM world_versions WHERE game_id = $2 AND hash = $3)", {object, game_id, hash});
                transaction.commit();

                auto same = database.query(world_query("w.id = $1"), {world_id});

                return {.body = json{{"world", world_json(same.front())}, {"version", version - 1}, {"unchanged", true}}.dump()};
            }
        }

        database.query("INSERT INTO world_versions (world_id, version, game_id, hash, size, bodies, triangles, source) VALUES ($1, $2, $3, $4, $5, $6, $7, $8::jsonb)",
                       {world_id, std::to_string(version), game_id, hash, std::to_string(size), std::to_string(world.bodies.size()),
                        std::to_string(world.triangles), world.source.dump()});
        database.query("UPDATE worlds SET version = $2, engine = $3, updated_at = now() WHERE id = $1", {world_id, std::to_string(version), engine});
        database.query("DELETE FROM storage_trash WHERE object = $1", {object});

        // The row is locked now, so no sweep is at it: bytes that are here stay
        if (!ansekai::storage::object_size(object))
        {
            return error_response(500, "storage_failed");
        }

        // Old versions go unless a version of a template opens with them, the trigger sends a file no version uses anymore to the trash
        database.query("DELETE FROM world_versions w WHERE w.world_id = $1 AND w.version <= $2 AND NOT EXISTS (SELECT 1 FROM room_template_versions t "
                       "WHERE t.world_id = w.world_id AND t.world_version = w.version)",
                       {world_id, std::to_string(version - ansekai::worlds::kKeptVersions)});
        transaction.commit();

        auto made = database.query(world_query("w.id = $1"), {world_id});

        return {.status = 201, .body = json{{"world", world_json(made.front())}, {"version", version}}.dump()};
    }

    // Keep a checked file as the next version of the world with that name, a new locked world when there is none
    Response keep_upload(const std::string &user_id, const std::string &game_id, const std::string &name, const std::string &engine, const std::string &file)
    {
        static ansekai::limits::Limiter limiter;
        auto &database = ansekai::db::thread_connection();

        // Everything that costs nothing comes before the file is looked at
        if (!ansekai::games::find_game(database, user_id, game_id))
        {
            return error_response(404, "game_not_found");
        }

        if (auto stopped = ansekai::games::refuse_stopped(database, game_id))
        {
            return *stopped;
        }

        if (auto verdict = limiter.check(game_id, {.rules = {kUploadsOfGame}, .allow = {}, .block = {}}, ""); verdict.status != 0)
        {
            return {.status = 429,
                    .body = json{{"error", "rate_limited"}, {"retryAfter", verdict.retry_after}}.dump(),
                    .headers = {{"Retry-After", std::to_string(verdict.retry_after)}}};
        }

        std::string hash = ansekai::auth::sha256_hex(file);
        std::string object = ansekai::worlds::object_name(game_id, hash);
        bool stored = !database.query("SELECT 1 FROM world_versions WHERE game_id = $1 AND hash = $2 LIMIT 1", {game_id, hash}).empty();
        std::shared_ptr<ansekai::storage::Reservation> reservation;

        // The bytes hold their room on the disk and in the worlds of the game until they have their row, uploads at once count each other
        if (!stored)
        {
            std::string refusal;
            auto bytes = database.query("SELECT COALESCE(sum(size), 0) FROM (SELECT DISTINCT hash, size FROM world_versions WHERE game_id = $1) files", {game_id});

            reservation = ansekai::storage::reserve(file.size(), "worlds:" + game_id, std::stoll(*bytes.front()[0]), ansekai::worlds::kMaxGameBytes, refusal);

            if (!reservation)
            {
                return refusal == "disk_full" ? error_response(507, "disk_full") : error_response(413, "worlds_full");
            }
        }

        // A level is built here once, a server that ended with levels or code of this game doesn't build another one
        if (ansekai::core::crashes::resting(game_id, user_id))
        {
            return {.status = 400, .body = json{{"error", "invalid_world"}, {"message", ansekai::core::crashes::kRests}}.dump()};
        }

        ansekai::core::crashes::Running running(game_id, user_id);
        auto world = ansekai::worlds::parse(file);

        if (!world)
        {
            return {.status = 400, .body = json{{"error", "invalid_world"}, {"message", world.error()}}.dump()};
        }

        // Jolt makes its shapes once here, a file it can't make shapes of never reaches a room
        if (auto built = ansekai::worlds::build(*world); !built)
        {
            return {.status = 400, .body = json{{"error", "invalid_world"}, {"message", built.error()}}.dump()};
        }

        // The trash takes the bytes if the version never gets its row, a crash in between leaves nothing. It also keeps the sweep away from bytes
        // that are on their way out from an older version, or waits until it took them
        database.query("INSERT INTO storage_trash (object, due_at) VALUES ($1, now() + interval '1 day') ON CONFLICT (object) DO UPDATE SET due_at = now() + interval '1 day'",
                       {object});

        // Another version may have them already, the disk says if it really does
        if (ansekai::storage::object_size(object) != file.size() && !ansekai::storage::put_object(object, file))
        {
            return error_response(500, "storage_failed");
        }

        Response answer = add_version(database, game_id, name, engine, object, hash, file.size(), *world);

        // A version that was refused needs no bytes: the sweep takes them now, unless another version has them
        if (answer.status >= 400)
        {
            database.query("UPDATE storage_trash SET due_at = '-infinity' WHERE object = $1", {object});
        }

        return answer;
    }

    std::optional<std::string> from_base64(std::string_view text)
    {
        if (text.size() % 4 != 0)
        {
            return std::nullopt;
        }

        std::string bytes(3 * (text.size() / 4), '\0');
        int written = EVP_DecodeBlock(reinterpret_cast<unsigned char *>(bytes.data()), reinterpret_cast<const unsigned char *>(text.data()), static_cast<int>(text.size()));

        if (written < 0)
        {
            return std::nullopt;
        }

        // The block counts the padding as zeros, the size comes back without them
        bytes.resize(static_cast<std::size_t>(written) - (text.ends_with("==") ? 2 : text.ends_with("=") ? 1 : 0));

        return bytes;
    }

    // The editor of the panel saves a world it made as its next version: a file of primitives, small enough to go as base64 in JSON
    Response save_world(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        auto game = body.is_object() ? panel_game(request, text_field(body, "gameId")) : std::nullopt;
        std::string world_id = body.is_object() ? text_field(body, "worldId") : "";
        auto user = ansekai::auth::request_user(request);

        if (!game || !user || !is_uuid(world_id))
        {
            return error_response(404, "world_not_found");
        }

        auto rows = ansekai::db::thread_connection().query("SELECT name FROM worlds WHERE id = $1 AND game_id = $2", {world_id, *game});

        if (rows.empty())
        {
            return error_response(404, "world_not_found");
        }

        std::string text = body["file"].is_string() ? body["file"].get<std::string>() : "";
        auto file = text.size() <= kMaxPanelFile / 3 * 4 + 4 ? from_base64(text) : std::nullopt;

        if (!file)
        {
            return error_response(400, "invalid_world");
        }

        return keep_upload(user->id, *game, *rows.front()[0], "panel", *file);
    }

    // The body of an upload is held until it is whole, then it is checked and kept on the thread pool
    class Upload : public Exchange, public std::enable_shared_from_this<Upload>
    {
    public:
        Upload(StreamContext context, std::string user_id, std::string game_id, std::string name, std::string engine, uint64_t size)
            : context_(context), user_id_(std::move(user_id)), game_id_(std::move(game_id)), name_(std::move(name)), engine_(std::move(engine)), size_(size)
        {
            file_.reserve(static_cast<std::size_t>(size));
        }

        ~Upload() override
        {
            end_upload(game_id_);
        }

        void write(std::string bytes, std::function<void(bool)> done) override
        {
            // More than the head said is no file of this upload
            if (file_.size() + bytes.size() > size_)
            {
                done(false);
                return;
            }

            file_ += bytes;
            done(true);
        }

        void finish(std::function<void(Response)> answer) override
        {
            if (file_.size() != size_)
            {
                answer(error_response(400, "incomplete_upload"));
                return;
            }

            bool accepted = context_.blocking.submit(ansekai::core::Lane{"worlds:" + game_id_, "game:" + game_id_}, [returning = ansekai::http::Returning(context_.jobs), self = shared_from_this(), answer]
            {
                Response response = self->keep();

                self->context_.loop.post([answer, response] { answer(response); });
            });

            if (!accepted)
            {
                answer(ansekai::http::busy_response());
            }
        }

    private:
        Response keep()
        {
            try
            {
                return keep_upload(user_id_, game_id_, name_, engine_, file_);
            }
            catch (const std::exception &error)
            {
                std::cerr << "world upload failed: " << error.what() << std::endl;
                return error_response(500, "server_error");
            }
        }

        StreamContext context_;
        std::string user_id_;
        std::string game_id_;
        std::string name_;
        std::string engine_;
        uint64_t size_;
        std::string file_;
    };

    std::expected<std::shared_ptr<Exchange>, Response> open_upload(const Request &request, uint64_t body_size, StreamContext context)
    {
        auto ticket = read_local_ticket(request.header("X-Ansekai-Ticket"));

        if (!ticket)
        {
            if (auto member = ansekai::network::homes::read_member_ticket(request, kUploadPurpose))
            {
                ticket = Uploader{member->user, member->game};
            }
        }

        if (!ticket || !is_uuid(ticket->user) || !is_uuid(ticket->game))
        {
            return std::unexpected(error_response(401, "invalid_ticket"));
        }

        std::string name = request.query_value("name");
        std::string engine = request.query_value("engine");

        if (!valid_name(name))
        {
            return std::unexpected(error_response(400, "invalid_name"));
        }

        if (!known_engine(engine))
        {
            return std::unexpected(error_response(400, "invalid_engine"));
        }

        if (body_size == 0)
        {
            return std::unexpected(error_response(400, "invalid_world"));
        }

        if (body_size > ansekai::worlds::kMaxFileSize)
        {
            return std::unexpected(error_response(413, "world_too_large"));
        }

        if (!begin_upload(ticket->game))
        {
            return std::unexpected(ansekai::http::busy_response());
        }

        // The upload gives the place of its game back when it goes, one that never came to be can't
        try
        {
            return std::make_shared<Upload>(context, ticket->user, ticket->game, name, engine, body_size);
        }
        catch (...)
        {
            end_upload(ticket->game);
            throw;
        }
    }
} // namespace

/**
 * Add the routes
 */
void ansekai::worlds::add_routes(Router &router)
{
    router.add("GET", "/api/game/worlds", [](const Request &request) { return list_worlds(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/world", [](const Request &request) { return world_detail(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/world/file", [](const Request &request) { return world_file(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/worlds/create", [](const Request &request) { return create_world(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/worlds/save", [](const Request &request) { return save_world(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/worlds/rename", [](const Request &request) { return rename_world(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/worlds/delete", [](const Request &request) { return delete_world(request); }, RouteMode::Blocking);
    router.add("POST", "/api/worlds/ticket", [](const Request &request) { return upload_ticket(request); }, RouteMode::Blocking);
    router.add_stream("POST", "/api/worlds/upload", open_upload);
}
