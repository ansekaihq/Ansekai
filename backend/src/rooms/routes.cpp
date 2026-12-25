#include "ansekai/rooms/rooms.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/kumi/graph.hpp"
#include "ansekai/logs/logs.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/plugins/code_cache.hpp"
#include "ansekai/plugins/history.hpp"
#include "ansekai/plugins/vm.hpp"
#include "ansekai/rooms/matching.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/rooms/sync.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <string>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::db::Value;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::players::GameAccess;
using ansekai::players::Player;
using ansekai::players::SessionState;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxSourceSize = 64 * 1024;
constexpr std::size_t kMaxNameSize = 64;
constexpr int kMaxTemplatesInGame = 50;
constexpr int kKeptVersions = 30;
constexpr int kRecentRooms = 20;
constexpr std::size_t kMaxSyncObjects = 64 * 1024; // Bytes of what a template says about its synced prefabs

namespace
{
    // The room a template is checked with, the code only loads and nothing reaches it
    class Draft final : public ansekai::plugins::RoomLink
    {
    public:
        std::string room_id() const override
        {
            return "";
        }

        std::string room_data() const override
        {
            return "null";
        }

        std::vector<std::string> room_players() const override
        {
            return {};
        }

        bool room_send(const std::string &, const std::string &) override
        {
            return false;
        }

        void room_broadcast(const std::string &) override
        {
        }

        bool room_kick(const std::string &) override
        {
            return false;
        }

        void room_close(const std::string &) override
        {
        }

        double room_time() const override
        {
            return 0;
        }

        std::optional<double> room_ping(const std::string &) const override
        {
            return std::nullopt;
        }

        // The code sees ansekai.history like in a real room
        ansekai::plugins::history::History *room_history() override
        {
            return &history_;
        }

    private:
        ansekai::plugins::history::History history_{1};
    };

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    ansekai::auth::Plan plan_of(Database &database, const std::string &game_id)
    {
        return *ansekai::auth::find_plan(*database.query("SELECT u.plan FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id}).front()[0]);
    }

    std::optional<std::string> panel_game(const Request &request, const std::string &game_id)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !is_uuid(game_id) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id))
        {
            return std::nullopt;
        }

        return game_id;
    }

    json plan_json(const ansekai::auth::Plan &plan)
    {
        return {{"maxTickRate", plan.max_room_tick_rate}, {"maxRooms", plan.max_rooms}};
    }

    Response code_error(std::string message)
    {
        return {.status = 400, .body = json{{"error", "code_error"}, {"message", std::move(message)}}.dump()};
    }

#define ANSEKAI_TEMPLATE_COLUMNS                                                                                                                                            \
    "id, name, tick_rate, max_players, empty_close, lifetime, live_version, to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), mode, delivery, encryption, key_exchange, match_size, match_wait, players_open"
#define ANSEKAI_TIME(column) "to_char(" column " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

    json template_json(const Row &row)
    {
        return {{"id", *row[0]},
                {"name", *row[1]},
                {"tickRate", std::stoi(*row[2])},
                {"maxPlayers", std::stoi(*row[3])},
                {"emptyClose", row[4] ? json(std::stoi(*row[4])) : json(nullptr)},
                {"lifetime", std::stoi(*row[5])},
                {"liveVersion", row[6] ? json(std::stoi(*row[6])) : json(nullptr)},
                {"updatedAt", *row[7]},
                {"connection", {{"mode", *row[8]}, {"delivery", *row[9]}, {"encryption", *row[10]}, {"keyExchange", *row[11]}}},
                {"matchSize", std::stoi(*row[12])},
                {"matchWait", std::stoi(*row[13])},
                {"playersOpen", *row[14] == "t"}};
    }

    json room_json(const Row &row)
    {
        return {{"id", *row[0]},
                {"template", *row[1]},
                {"node", *row[2]},
                {"region", *row[3]},
                {"tickRate", std::stoi(*row[4])},
                {"players", std::stoi(*row[5])},
                {"createdAt", *row[6]},
                {"closesAt", *row[7]},
                {"closedAt", row[8] ? json(*row[8]) : json(nullptr)},
                {"closeReason", row[9] ? json(*row[9]) : json(nullptr)}};
    }

    // The numbers of a template, the ones that aren't in the body keep what they were
    struct Settings
    {
        int tick_rate = 8;
        int max_players = 16;
        std::optional<int> empty_close;
        int lifetime = static_cast<int>(ansekai::rooms::kDefaultLifetimeSeconds);
        ansekai::rooms::Connection connection;
        int match_size = 2;
        int match_wait = 10;
        bool players_open = false;
    };

    // How players reach the rooms of a template, the same choices as the settings of a module
    std::optional<Response> read_connection(const json &body, ansekai::rooms::Connection &connection)
    {
        auto given = body.find("connection");

        if (given == body.end())
        {
            return std::nullopt;
        }

        if (!given->is_object())
        {
            return error_response(400, "invalid_connection");
        }

        std::string mode = given->value("mode", connection.mode);
        std::string delivery = given->value("delivery", connection.delivery);
        std::string encryption = given->value("encryption", connection.encryption);
        std::string key_exchange = given->value("keyExchange", connection.key_exchange);

        if (mode != "websocket" && mode != "webtransport" && mode != "tcp" && mode != "udp")
        {
            return error_response(400, "invalid_mode");
        }

        if (delivery != "reliable" && delivery != "reliable_unordered" && delivery != "sequenced" && delivery != "unreliable")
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

        connection = {mode, delivery, encryption, key_exchange};

        return std::nullopt;
    }

    std::optional<Response> read_settings(const json &body, const ansekai::auth::Plan &plan, Settings &settings)
    {
        auto number = [&body](const char *name) -> std::optional<int64_t>
        {
            auto field = body.find(name);

            return field != body.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
        };

        if (auto rate = number("tickRate"))
        {
            if (std::ranges::find(ansekai::rooms::kTickRates, *rate) == ansekai::rooms::kTickRates.end())
            {
                return error_response(400, "invalid_tick_rate");
            }

            if (*rate > plan.max_room_tick_rate)
            {
                return error_response(403, "tick_rate_over_plan");
            }

            settings.tick_rate = static_cast<int>(*rate);
        }

        if (auto players = number("maxPlayers"))
        {
            if (*players < 1 || *players > ansekai::rooms::kMaxPlayers)
            {
                return error_response(400, "invalid_max_players");
            }

            settings.max_players = static_cast<int>(*players);
        }

        if (body.contains("emptyClose"))
        {
            auto seconds = number("emptyClose");

            if (!body["emptyClose"].is_null() && (!seconds || *seconds < 1 || *seconds > ansekai::rooms::kMaxLifetimeSeconds))
            {
                return error_response(400, "invalid_empty_close");
            }

            settings.empty_close = seconds ? std::optional(static_cast<int>(*seconds)) : std::nullopt;
        }

        if (auto lifetime = number("lifetime"))
        {
            if (*lifetime < 10 || *lifetime > ansekai::rooms::kMaxLifetimeSeconds)
            {
                return error_response(400, "invalid_lifetime");
            }

            settings.lifetime = static_cast<int>(*lifetime);
        }

        if (auto size = number("matchSize"))
        {
            if (*size < 1 || *size > ansekai::rooms::kMaxPlayers)
            {
                return error_response(400, "invalid_match_size");
            }

            settings.match_size = static_cast<int>(*size);
        }

        if (auto wait = number("matchWait"))
        {
            if (*wait < 0 || *wait > 600)
            {
                return error_response(400, "invalid_match_wait");
            }

            settings.match_wait = static_cast<int>(*wait);
        }

        if (auto open = body.find("playersOpen"); open != body.end())
        {
            if (!open->is_boolean())
            {
                return error_response(400, "invalid_players_open");
            }

            settings.players_open = open->get<bool>();
        }

        return read_connection(body, settings.connection);
    }

    std::optional<std::string> optional_text(const std::optional<int> &value)
    {
        return value ? std::optional(std::to_string(*value)) : std::nullopt;
    }

    Response panel_list(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        json templates = json::array();
        json open = json::array();
        json recent = json::array();

        for (const Row &row : database.query("SELECT " ANSEKAI_TEMPLATE_COLUMNS " FROM room_templates WHERE game_id = $1 ORDER BY name", {*game}))
        {
            templates.push_back(template_json(row));
        }

        constexpr const char *kRoomColumns = "SELECT id, template_name, node, region, tick_rate, players, " ANSEKAI_TIME("created_at") ", " ANSEKAI_TIME("closes_at") ", " ANSEKAI_TIME(
            "closed_at") ", close_reason FROM rooms ";

        for (const Row &row : database.query(std::string(kRoomColumns) + "WHERE game_id = $1 AND open ORDER BY created_at DESC", {*game}))
        {
            open.push_back(room_json(row));
        }

        for (const Row &row : database.query(std::string(kRoomColumns) + "WHERE game_id = $1 AND NOT open ORDER BY closed_at DESC LIMIT " + std::to_string(kRecentRooms), {*game}))
        {
            recent.push_back(room_json(row));
        }

        json logs = json::array();

        for (json line : ansekai::logs::recent(database, "room", *game))
        {
            line["template"] = line["name"];
            line.erase("name");
            logs.push_back(std::move(line));
        }

        return {.body = json{{"templates", templates},
                             {"open", open},
                             {"recent", recent},
                             {"logs", logs},
                             {"tickRates", ansekai::rooms::kTickRates},
                             {"regions", ansekai::rooms::regions_of(database, *game)},
                             {"plan", plan_json(plan_of(database, *game))},
                             {"dollarsPerMegabyteMinute", ansekai::usage::kDollarsPerMegabyteMinute},
                             {"dollarsPerMillionTicks", ansekai::usage::kDollarsPerMillionTicks}}
                            .dump()};
    }

    // The reports of cheats of the rooms of a game, newest first, and the players they are about: the panel lists them and who stands out
    Response panel_cheats(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        json reports = json::array();
        std::set<std::string> ids;

        for (const json &line : ansekai::logs::recent(database, "cheat", *game))
        {
            json report = ansekai::core::parse_json(line.value("message", std::string()));

            if (!report.is_object() || !report["player"].is_string())
            {
                continue;
            }

            report["template"] = line["name"];
            report["at"] = line["at"];

            if (is_uuid(report["player"].get<std::string>()))
            {
                ids.insert(report["player"].get<std::string>());
            }

            reports.push_back(std::move(report));
        }

        // A player with an email is shown by it, a guest by the start of its id. Only a person in the panel sees emails: a deploy key or the token of
        // a program reads the reports by the ids of the players, an email is personal data a CI doesn't need
        json players = json::object();
        auto ticket = ansekai::network::homes::read_ticket(request);
        bool person = request.header("Authorization").empty() && (!ticket || ticket->person);

        if (!ids.empty() && person)
        {
            std::string list = "{";

            for (const std::string &id : ids)
            {
                list += (list.size() > 1 ? "," : "") + id;
            }

            for (const Row &row : database.query("SELECT id, email FROM players WHERE game_id = $1 AND id = ANY($2::uuid[])", {*game, list + "}"}))
            {
                players[*row[0]] = row[1] ? json(*row[1]) : json(nullptr);
            }
        }

        return {.body = json{{"reports", reports}, {"players", players}}.dump()};
    }

    Response panel_detail(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));
        std::string id = request.query_value("templateId");

        if (!game || !is_uuid(id))
        {
            return error_response(404, "template_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT " ANSEKAI_TEMPLATE_COLUMNS ", source, graph::text FROM room_templates WHERE id = $1 AND game_id = $2", {id, *game});

        if (rows.empty())
        {
            return error_response(404, "template_not_found");
        }

        json item = template_json(rows.front());
        json versions = json::array();

        item["source"] = *rows.front()[15];
        item["graph"] = ansekai::kumi::graph_json(rows.front()[16]);

        // The code that is saved is the code that runs, a tool like the CLI publishes only what changed
        item["savedIsLive"] = !database.query("SELECT 1 FROM room_templates t JOIN room_template_versions v ON v.template_id = t.id AND v.version = t.live_version "
                                              "WHERE t.id = $1 AND v.source = t.source",
                                              {id})
                                   .empty();

        for (const Row &row : database.query("SELECT version, " ANSEKAI_TIME("created_at") ", graph IS NOT NULL FROM room_template_versions WHERE template_id = $1 ORDER BY version DESC", {id}))
        {
            versions.push_back({{"version", std::stoi(*row[0])}, {"createdAt", *row[1]}, {"kumi", *row[2] == "t"}});
        }

        item["versions"] = versions;

        // The world the draft names and the one the live version opens with, a newer version of it reaches rooms with the next publish
        auto world = database.query("SELECT w.id, w.name, w.version, v.world_version, t.kick_suspicion, t.interest_radius, t.sync_objects::text FROM room_templates t LEFT JOIN worlds w ON w.id = t.world_id "
                                    "LEFT JOIN room_template_versions v ON v.template_id = t.id AND v.version = t.live_version AND v.world_id = t.world_id WHERE t.id = $1",
                                    {id});
        const Row &bound = world.front();

        item["world"] = bound[0] ? json{{"id", *bound[0]}, {"name", *bound[1]}, {"version", std::stoi(*bound[2])}, {"liveVersion", bound[3] ? json(std::stoi(*bound[3])) : json(nullptr)}}
                                 : json(nullptr);
        item["kickSuspicion"] = bound[4] ? json(std::stod(*bound[4])) : json(nullptr);
        item["interestRadius"] = bound[5] ? json(std::stod(*bound[5])) : json(nullptr);
        item["syncObjects"] = ansekai::core::parse_json(*bound[6]);

        return {.body = json{{"template", item}, {"tickRates", ansekai::rooms::kTickRates}, {"plan", plan_json(plan_of(database, *game))}}.dump()};
    }

    struct PanelCall
    {
        json body;
        std::string game;
        std::string item; // The template
    };

    std::optional<Response> read_call(const Request &request, PanelCall &call, bool needs_template)
    {
        call.body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !call.body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(call.body, "gameId"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        call.game = *game;

        if (!needs_template)
        {
            return std::nullopt;
        }

        call.item = text_field(call.body, "templateId");

        if (!is_uuid(call.item) || ansekai::db::thread_connection().query("SELECT 1 FROM room_templates WHERE id = $1 AND game_id = $2", {call.item, call.game}).empty())
        {
            return error_response(404, "template_not_found");
        }

        return std::nullopt;
    }

    Response panel_create(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, false))
        {
            return *stop;
        }

        std::string name = text_field(call.body, "name");
        std::string source = text_field(call.body, "source");

        if (name.size() > kMaxNameSize || !ansekai::data::valid_key(name))
        {
            return error_response(400, "invalid_name");
        }

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto graph = ansekai::kumi::read_graph(call.body);

        if (!graph.valid)
        {
            return error_response(400, "invalid_graph");
        }

        auto &database = ansekai::db::thread_connection();
        auto plan = plan_of(database, call.game);
        Settings settings;

        settings.tick_rate = std::min(settings.tick_rate, plan.max_room_tick_rate);

        if (auto stop = read_settings(call.body, plan, settings))
        {
            return *stop;
        }

        ansekai::db::Transaction transaction(database);

        ansekai::db::line_up(database, "templates:" + call.game);

        if (std::stoi(*database.query("SELECT count(*) FROM room_templates WHERE game_id = $1", {call.game}).front()[0]) >= kMaxTemplatesInGame)
        {
            return error_response(403, "too_many_templates");
        }

        try
        {
            const auto &connection = settings.connection;
            auto rows = database.query("INSERT INTO room_templates (game_id, name, tick_rate, max_players, empty_close, lifetime, source, mode, delivery, encryption, key_exchange, "
                                       "match_size, match_wait, players_open, graph) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12, $13, $14, $15::jsonb) RETURNING id",
                                       {call.game, name, std::to_string(settings.tick_rate), std::to_string(settings.max_players), optional_text(settings.empty_close),
                                        std::to_string(settings.lifetime), source, connection.mode, connection.delivery, connection.encryption, connection.key_exchange,
                                        std::to_string(settings.match_size), std::to_string(settings.match_wait), settings.players_open ? "true" : "false", graph.text});

            transaction.commit();

            return {.status = 201, .body = json{{"id", *rows.front()[0]}}.dump()};
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }

            return error_response(409, "name_taken");
        }
    }

    // The code and the numbers are saved together, rooms that are open keep what they were opened with
    Response panel_save(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, true))
        {
            return *stop;
        }

        auto &database = ansekai::db::thread_connection();
        const auto row = database.query("SELECT tick_rate, max_players, empty_close, lifetime, source, mode, delivery, encryption, key_exchange, match_size, match_wait, players_open "
                                        "FROM room_templates WHERE id = $1",
                                        {call.item})
                             .front();
        Settings settings = {std::stoi(*row[0]), std::stoi(*row[1]), row[2] ? std::optional(std::stoi(*row[2])) : std::nullopt, std::stoi(*row[3]), {*row[5], *row[6], *row[7], *row[8]},
                             std::stoi(*row[9]), std::stoi(*row[10]), *row[11] == "t"};
        auto plan = plan_of(database, call.game);
        auto source = call.body.find("source");

        // A plan that went down doesn't stop the code from being saved, only a higher rate is refused
        settings.tick_rate = std::min(settings.tick_rate, plan.max_room_tick_rate);

        if (auto stop = read_settings(call.body, plan, settings))
        {
            return *stop;
        }

        std::string text = source != call.body.end() && source->is_string() ? source->get<std::string>() : *row[4];

        if (text.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto graph = ansekai::kumi::read_graph(call.body);

        if (!graph.valid)
        {
            return error_response(400, "invalid_graph");
        }

        const auto &connection = settings.connection;

        // The suspicion that kicks a player, between 0 and 1 without either end, null kicks nobody
        if (auto kick = call.body.find("kickSuspicion"); kick != call.body.end())
        {
            if (!kick->is_null() && (!kick->is_number() || kick->get<double>() <= 0 || kick->get<double>() >= 1))
            {
                return error_response(400, "invalid_kick_suspicion");
            }

            database.query("UPDATE room_templates SET kick_suspicion = $2 WHERE id = $1",
                           {call.item, kick->is_null() ? std::nullopt : Value(std::to_string(kick->get<double>()))});
        }

        // How far a player sees synced objects, 1 to 10000 meters, null sends every object to everyone
        if (auto interest = call.body.find("interestRadius"); interest != call.body.end())
        {
            if (!interest->is_null() && (!interest->is_number() || interest->get<double>() < 1 || interest->get<double>() > 10000))
            {
                return error_response(400, "invalid_interest_radius");
            }

            database.query("UPDATE room_templates SET interest_radius = $2 WHERE id = $1",
                           {call.item, interest->is_null() ? std::nullopt : Value(std::to_string(interest->get<double>()))});
        }

        // The shape and the speed of each synced prefab, a room checks the objects of players with them
        if (auto objects = call.body.find("syncObjects"); objects != call.body.end())
        {
            if (!ansekai::rooms::read_prefabs(*objects))
            {
                return error_response(400, "invalid_sync_objects");
            }

            json kept = json::array();

            // Only the fields a room reads
            for (const json &object : *objects)
            {
                json item = json::object();

                for (const char *name : {"prefab", "shape", "center", "maxSpeed", "step", "skin"})
                {
                    if (object.contains(name))
                    {
                        item[name] = object[name];
                    }
                }

                kept.push_back(std::move(item));
            }

            std::string text = kept.dump(-1, ' ', false, json::error_handler_t::replace);

            if (text.size() > kMaxSyncObjects || !ansekai::data::storable(kept))
            {
                return error_response(400, "invalid_sync_objects");
            }

            database.query("UPDATE room_templates SET sync_objects = $2::jsonb WHERE id = $1", {call.item, text});
        }

        // A world of the same game, null takes it away, no field keeps the one there
        if (auto world = call.body.find("worldId"); world != call.body.end())
        {
            if (world->is_null())
            {
                database.query("UPDATE room_templates SET world_id = NULL WHERE id = $1", {call.item});
            }
            else if (!world->is_string() || !is_uuid(world->get<std::string>()) ||
                     database.query("UPDATE room_templates SET world_id = $2 WHERE id = $1 AND EXISTS (SELECT 1 FROM worlds WHERE id = $2 AND game_id = $3) RETURNING id",
                                    {call.item, world->get<std::string>(), call.game})
                         .empty())
            {
                return error_response(404, "world_not_found");
            }
        }

        // A save without a graph keeps the one there, like one without code keeps the code
        database.query("UPDATE room_templates SET tick_rate = $2, max_players = $3, empty_close = $4, lifetime = $5, source = $6, mode = $7, delivery = $8, encryption = $9, "
                       "key_exchange = $10, match_size = $11, match_wait = $12, players_open = $13, graph = CASE WHEN $14 THEN $15::jsonb ELSE graph END, updated_at = now() WHERE id = $1",
                       {call.item, std::to_string(settings.tick_rate), std::to_string(settings.max_players), optional_text(settings.empty_close), std::to_string(settings.lifetime), text,
                        connection.mode, connection.delivery, connection.encryption, connection.key_exchange, std::to_string(settings.match_size), std::to_string(settings.match_wait),
                        settings.players_open ? "true" : "false", graph.present ? "true" : "false", graph.text});

        return {.body = "{}"};
    }

    // New rooms take the new code, the open ones finish with the code they started with
    Response put_live(Database &database, const PanelCall &call, const std::string &name, const std::string &source, std::optional<int> version)
    {
        auto compiled = ansekai::plugins::compile_for(database, call.game, source);

        if (!compiled.error.empty())
        {
            return code_error(compiled.error);
        }

        Draft draft;
        auto access = ansekai::players::find_access_by_id(database, call.game, "plugins");
        ansekai::plugins::LoopMachine machine(*access, name, compiled.bytecode, &draft);

        if (!machine.error().empty())
        {
            return code_error(machine.error());
        }

        int live = version.value_or(0);
        Transaction transaction(database);

        if (!version)
        {
            // The version keeps the world as it is now, a world without a version yet has nothing to open with
            auto world = database.query("SELECT w.id, w.version, v.hash FROM room_templates t JOIN worlds w ON w.id = t.world_id "
                                        "LEFT JOIN world_versions v ON v.world_id = w.id AND v.version = w.version WHERE t.id = $1",
                                        {call.item});

            if (!world.empty() && !world.front()[2])
            {
                return error_response(409, "world_empty");
            }

            live = std::stoi(*database.query("SELECT COALESCE(max(version), 0) + 1 FROM room_template_versions WHERE template_id = $1", {call.item}).front()[0]);

            database.query("INSERT INTO room_template_versions (template_id, version, source, graph, world_id, world_version, world_hash) "
                           "VALUES ($1, $2, $3, (SELECT graph FROM room_templates WHERE id = $1), $4, $5::int, $6)",
                           {call.item, std::to_string(live), source, world.empty() ? std::nullopt : Value(*world.front()[0]),
                            world.empty() ? std::nullopt : Value(*world.front()[1]), world.empty() ? std::nullopt : Value(*world.front()[2])});
            database.query("DELETE FROM room_template_versions WHERE template_id = $1 AND version <= $2", {call.item, std::to_string(live - kKeptVersions)});
        }

        database.query("UPDATE room_templates SET live_version = $1, updated_at = now() WHERE id = $2", {std::to_string(live), call.item});
        transaction.commit();

        return {.body = json{{"liveVersion", live}}.dump()};
    }

    Response panel_publish(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, true))
        {
            return *stop;
        }

        auto &database = ansekai::db::thread_connection();
        const auto row = database.query("SELECT name, source FROM room_templates WHERE id = $1", {call.item}).front();

        return put_live(database, call, *row[0], *row[1], std::nullopt);
    }

    Response panel_rollback(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, true))
        {
            return *stop;
        }

        auto version = call.body.find("version");

        if (version == call.body.end() || !version->is_number_integer())
        {
            return error_response(400, "invalid_version");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT t.name, v.source FROM room_template_versions v JOIN room_templates t ON t.id = v.template_id WHERE v.template_id = $1 AND v.version = $2",
                                   {call.item, std::to_string(version->get<int64_t>())});

        if (rows.empty())
        {
            return error_response(404, "version_not_found");
        }

        // A version whose world was deleted since has nothing to open its rooms with
        if (!database.query("SELECT 1 FROM room_template_versions v WHERE v.template_id = $1 AND v.version = $2 AND v.world_id IS NOT NULL "
                            "AND NOT EXISTS (SELECT 1 FROM world_versions w WHERE w.world_id = v.world_id AND w.version = v.world_version)",
                            {call.item, std::to_string(version->get<int64_t>())})
                 .empty())
        {
            return error_response(409, "world_gone");
        }

        return put_live(database, call, *rows.front()[0], *rows.front()[1], version->get<int>());
    }

    // Open rooms of the template keep running until they end, their code is in memory
    Response panel_delete(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, true))
        {
            return *stop;
        }

        ansekai::db::thread_connection().query("DELETE FROM room_templates WHERE id = $1", {call.item});

        return {.body = "{}"};
    }

    int open_status(const std::string &code)
    {
        return code == "template_not_found" || code == "player_not_found" ? 404
               : code == "too_many_rooms" || code == "region_not_allowed" || code == "players_cant_open" ? 403
               : code == "template_not_published" ? 409
               : code == "line_full" ? 429
               : code == "region_unavailable" || code == "region_updating" ? 503
               : 400;
    }

    Response panel_open(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, false))
        {
            return *stop;
        }

        ansekai::rooms::Options options;
        auto lifetime = call.body.find("lifetime");
        auto data = call.body.find("data");

        if (lifetime != call.body.end() && !lifetime->is_null())
        {
            if (!lifetime->is_number_integer())
            {
                return error_response(400, "invalid_lifetime");
            }

            options.lifetime_seconds = lifetime->get<int64_t>();
        }

        if (data != call.body.end())
        {
            options.data = data->dump();

            if (!ansekai::data::storable(*data) || options.data.size() > ansekai::data::kMaxValueSize)
            {
                return error_response(400, "invalid_data");
            }
        }

        options.region = text_field(call.body, "region");

        auto room = ansekai::rooms::open(ansekai::db::thread_connection(), call.game, text_field(call.body, "template"), options);

        if (!room)
        {
            return error_response(open_status(room.error()), room.error());
        }

        return {.status = 201, .body = json{{"id", *room}}.dump()};
    }

    // The regions a game opens rooms in, the plan says how many it may pick
    Response panel_regions(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        auto picked = json::parse(*database.query("SELECT array_to_json(room_regions)::text FROM games WHERE id = $1", {*game}).front()[0]);

        return {.body = json{{"selected", picked},
                             {"active", ansekai::rooms::regions_of(database, *game)},
                             {"available", ansekai::rooms::network::regions(database)},
                             {"home", ansekai::site::settings()->region},
                             {"max", ansekai::rooms::extra_regions(database, *game) ? static_cast<int>(ansekai::rooms::network::regions(database).size()) : plan_of(database, *game).max_room_regions},
                             {"extraRegions", ansekai::rooms::extra_regions(database, *game)}}
                            .dump()};
    }

    Response panel_save_regions(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, false))
        {
            return *stop;
        }

        auto &database = ansekai::db::thread_connection();
        auto given = call.body.find("regions");
        std::vector<std::string> regions;
        json known = ansekai::rooms::network::regions(database);

        if (given == call.body.end() || !given->is_array())
        {
            return error_response(400, "invalid_regions");
        }

        for (const json &region : *given)
        {
            bool exists = region.is_string() && std::ranges::any_of(known, [&region](const json &item) { return item["name"] == region; });

            if (!exists)
            {
                return error_response(400, "unknown_region");
            }

            if (std::ranges::find(regions, region.get<std::string>()) == regions.end())
            {
                regions.push_back(region.get<std::string>());
            }
        }

        if (!ansekai::rooms::extra_regions(database, call.game) && static_cast<int>(regions.size()) > plan_of(database, call.game).max_room_regions)
        {
            return error_response(403, "too_many_regions");
        }

        database.query("UPDATE games SET room_regions = ARRAY(SELECT json_array_elements_text($2::json)) WHERE id = $1", {call.game, json(regions).dump()});

        return {.body = json{{"active", ansekai::rooms::regions_of(database, call.game)}}.dump()};
    }

    Response panel_close(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, false))
        {
            return *stop;
        }

        std::string room = text_field(call.body, "roomId");

        if (!is_uuid(room) || !ansekai::rooms::close(call.game, room, "panel"))
        {
            return error_response(404, "room_not_found");
        }

        return {.body = "{}"};
    }

    // The newest open room that a player was sent to, by code or by the one who opened it
    Response current_room(const GameAccess &access, const Player &player)
    {
        auto rows = ansekai::db::thread_connection().query("SELECT r.id FROM room_players p JOIN rooms r ON r.id = p.room_id WHERE p.player_id = $1 AND r.game_id = $2 AND r.open "
                                                           "ORDER BY p.added_at DESC LIMIT 5",
                                                           {player.id, access.game_id});

        for (const Row &row : rows)
        {
            if (auto room = ansekai::rooms::describe(access.game_id, *row[0]))
            {
                return {.body = R"({"room":)" + *room + "}"};
            }
        }

        return {.body = R"({"room":null})"};
    }

    Response join_room(const GameAccess &access, const Player &player, const json &params)
    {
        std::string room = text_field(params, "room");

        if (!is_uuid(room))
        {
            return error_response(404, "room_not_found");
        }

        auto entry = ansekai::rooms::join(access.game_id, room, player.id);

        // It is about to start and enough others wait for it already. The SDKs ask again after about this time, three times
        if (!entry && entry.error() == "busy")
        {
            Response busy = error_response(503, "busy");

            busy.headers.emplace_back("Retry-After", "2");

            return busy;
        }

        if (!entry)
        {
            int status = entry.error() == "room_not_found" ? 404 : entry.error() == "room_full" ? 409 : entry.error() == "room_unavailable" ? 503 : 403;

            return error_response(status, entry.error());
        }

        json described = json::parse(ansekai::rooms::describe(access.game_id, room).value_or("null"));

        return {.body = json{{"ticket", entry->ticket}, {"url", entry->url}, {"room", described}, {"webtransport", entry->webtransport}}.dump()};
    }

    // A player looks for a room: it waits in the line of the template in a region until matching opens one for it
    Response match_room(const GameAccess &access, const Player &player, const json &params)
    {
        auto region = ansekai::rooms::matching::enter(ansekai::db::thread_connection(), access.game_id, player.id, text_field(params, "template"), text_field(params, "region"));

        if (!region)
        {
            return error_response(open_status(region.error()), region.error());
        }

        return {.body = json{{"waiting", true}, {"region", *region}}.dump()};
    }

    // Where a player stands: in a room, in line, or neither
    Response match_state(const GameAccess &access, const Player &player)
    {
        Response current = current_room(access, player);
        json body = json::parse(current.body);

        body["waiting"] = ansekai::rooms::matching::waiting(access.game_id, player.id);

        return {.body = body.dump()};
    }

    // A template can let players open rooms themselves, in any region the game picked
    Response create_room(const GameAccess &access, const Player &player, const json &params)
    {
        auto &database = ansekai::db::thread_connection();
        std::string name = text_field(params, "template");
        auto rows = database.query("SELECT players_open FROM room_templates WHERE game_id = $1 AND name = $2", {access.game_id, name});

        if (rows.empty())
        {
            return error_response(404, "template_not_found");
        }

        if (*rows.front()[0] != "t")
        {
            return error_response(403, "players_cant_open");
        }

        ansekai::rooms::Options options;
        auto data = params.find("data");

        options.region = text_field(params, "region");

        if (data != params.end())
        {
            options.data = data->dump();

            if (!ansekai::data::storable(*data) || options.data.size() > ansekai::data::kMaxValueSize)
            {
                return error_response(400, "invalid_data");
            }
        }

        auto room = ansekai::rooms::open(database, access.game_id, name, options);

        if (!room)
        {
            return error_response(open_status(room.error()), room.error());
        }

        // The one who opened it finds it like a room code sent it to
        database.query("INSERT INTO room_players (room_id, player_id, invited) VALUES ($1, $2, false) ON CONFLICT DO NOTHING", {*room, player.id});

        return {.status = 201, .body = json{{"room", json::parse(ansekai::rooms::describe(access.game_id, *room).value_or("null"))}}.dump()};
    }

    // Open rooms a player can join, of a template or a region when it says so
    Response list_rooms(const GameAccess &access, const Player &player, const json &params)
    {
        std::string name = text_field(params, "template");
        std::string region = text_field(params, "region");
        json rooms = json::array();

        for (const Row &row : ansekai::db::thread_connection().query(
                 "SELECT r.id FROM rooms r LEFT JOIN room_templates t ON t.id = r.template_id WHERE r.game_id = $1 AND r.open AND ($2 = '' OR r.template_name = $2) "
                 "AND ($3 = '' OR r.region = $3) AND r.players < COALESCE(t.max_players, 1000) "
                 "AND (NOT EXISTS (SELECT 1 FROM room_players p WHERE p.room_id = r.id AND p.invited) OR EXISTS (SELECT 1 FROM room_players p WHERE p.room_id = r.id AND p.player_id = $4)) "
                 "ORDER BY r.created_at DESC LIMIT 50",
                 {access.game_id, name, region, player.id}))
        {
            if (auto room = ansekai::rooms::describe(access.game_id, *row[0]))
            {
                rooms.push_back(json::parse(*room));
            }
        }

        return {.body = json{{"rooms", rooms}}.dump()};
    }

    // The regions rooms of the game open in, with a server to ping so the SDK can find the nearest
    Response room_regions(const GameAccess &access)
    {
        auto &database = ansekai::db::thread_connection();
        auto allowed = ansekai::rooms::regions_of(database, access.game_id);
        json regions = json::array();

        for (json region : ansekai::rooms::network::regions(database))
        {
            // A region whose servers all update is left out, the SDK pings the rest and takes the nearest of them
            if (std::ranges::find(allowed, region.value("name", std::string())) != allowed.end() && region.value("open", 0) > 0)
            {
                regions.push_back({{"name", region["name"]}, {"probe", region["probe"]}});
            }
        }

        return {.body = json{{"regions", regions}, {"default", allowed.front()}}.dump()};
    }

    Response http_call(const Request &request, std::string_view method)
    {
        json params = ansekai::core::parse_json(request.body.empty() ? std::string_view("{}") : std::string_view(request.body));

        if (!params.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = ansekai::players::request_access(request, "plugins");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = ansekai::players::check_gate(*access, request.peer); stop.status != 0)
        {
            return ansekai::players::name_protocol(std::move(stop), *access);
        }

        return ansekai::players::name_protocol(ansekai::rooms::client_call(*access, method, params, ansekai::players::request_token(request)), *access);
    }
} // namespace

/**
 * Run a call of a game client
 */
Response ansekai::rooms::client_call(const GameAccess &access, std::string_view method, const json &params, std::string_view token)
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

    if (method == "rooms.join")
    {
        return join_room(access, player, params);
    }

    if (method == "rooms.current")
    {
        return match_state(access, player);
    }

    if (method == "rooms.match")
    {
        return match_room(access, player, params);
    }

    if (method == "rooms.cancel")
    {
        return {.body = json{{"waiting", false}, {"was", ansekai::rooms::matching::leave(access.game_id, player.id)}}.dump()};
    }

    if (method == "rooms.create")
    {
        return create_room(access, player, params);
    }

    if (method == "rooms.list")
    {
        return list_rooms(access, player, params);
    }

    if (method == "rooms.regions")
    {
        return room_regions(access);
    }

    return error_response(404, "unknown_method");
}

/**
 * Add the routes of /api/rooms and /api/game/rooms
 */
void ansekai::rooms::add_routes(Router &router, const core::Config &config, link::SessionTable &sessions)
{
    watch_sessions(sessions);

    auto add = [&router](const char *path, Response (*handler)(const Request &))
    {
        router.add("POST", path, handler, RouteMode::Blocking);
    };

    ansekai::players::add_client_route(router, "POST", "/api/rooms/join", [](const Request &request) { return http_call(request, "rooms.join"); });
    ansekai::players::add_client_route(router, "POST", "/api/rooms/current", [](const Request &request) { return http_call(request, "rooms.current"); });
    ansekai::players::add_client_route(router, "POST", "/api/rooms/match", [](const Request &request) { return http_call(request, "rooms.match"); });
    ansekai::players::add_client_route(router, "POST", "/api/rooms/cancel", [](const Request &request) { return http_call(request, "rooms.cancel"); });
    ansekai::players::add_client_route(router, "POST", "/api/rooms/create", [](const Request &request) { return http_call(request, "rooms.create"); });
    ansekai::players::add_client_route(router, "POST", "/api/rooms/list", [](const Request &request) { return http_call(request, "rooms.list"); });
    ansekai::players::add_client_route(router, "POST", "/api/rooms/regions", [](const Request &request) { return http_call(request, "rooms.regions"); });
    ansekai::players::add_client_route(router, "POST", "/api/rooms/link", [&config](const Request &request) { return open_link(config, request); });

    router.add("GET", "/api/game/rooms", [](const Request &request) { return panel_list(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/room-template", [](const Request &request) { return panel_detail(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/rooms/cheats", [](const Request &request) { return panel_cheats(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/rooms/regions", [](const Request &request) { return panel_regions(request); }, RouteMode::Blocking);

    add("/api/game/rooms/templates/create", panel_create);
    add("/api/game/rooms/templates/save", panel_save);
    add("/api/game/rooms/templates/publish", panel_publish);
    add("/api/game/rooms/templates/rollback", panel_rollback);
    add("/api/game/rooms/templates/delete", panel_delete);
    add("/api/game/rooms/open", panel_open);
    add("/api/game/rooms/close", panel_close);
    add("/api/game/rooms/regions", panel_save_regions);

    ansekai::rooms::network::add_routes(router);
}
