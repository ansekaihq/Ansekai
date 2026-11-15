#include "anteiku/rooms/rooms.hpp"

#include "anteiku/auth/plans.hpp"
#include "anteiku/auth/routes.hpp"
#include "anteiku/data/data.hpp"
#include "anteiku/games/modules.hpp"
#include "anteiku/logs/logs.hpp"
#include "anteiku/players/players.hpp"
#include "anteiku/players/routes.hpp"
#include "anteiku/plugins/history.hpp"
#include "anteiku/plugins/vm.hpp"
#include "anteiku/rooms/matching.hpp"
#include "anteiku/rooms/network.hpp"
#include "anteiku/site/site.hpp"
#include "anteiku/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::db::DatabaseError;
using anteiku::db::Row;
using anteiku::db::Transaction;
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
constexpr std::size_t kMaxSourceSize = 64 * 1024;
constexpr std::size_t kMaxNameSize = 64;
constexpr int kMaxTemplatesInGame = 50;
constexpr int kKeptVersions = 30;
constexpr int kRecentRooms = 20;

namespace
{
    // The room a template is checked with, the code only loads and nothing reaches it
    class Draft final : public anteiku::plugins::RoomLink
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

        // The code sees anteiku.history like in a real room
        anteiku::plugins::history::History *room_history() override
        {
            return &history_;
        }

    private:
        anteiku::plugins::history::History history_{1};
    };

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

    anteiku::auth::Plan plan_of(Database &database, const std::string &game_id)
    {
        return *anteiku::auth::find_plan(*database.query("SELECT u.plan FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id}).front()[0]);
    }

    std::optional<std::string> panel_game(const Request &request, const std::string &game_id)
    {
        auto user = anteiku::auth::request_user(request);

        if (!user || !is_uuid(game_id) || !anteiku::games::find_game(anteiku::db::thread_connection(), user->id, game_id))
        {
            return std::nullopt;
        }

        return game_id;
    }

    json plan_json(const anteiku::auth::Plan &plan)
    {
        return {{"maxTickRate", plan.max_room_tick_rate}, {"maxRooms", plan.max_rooms}};
    }

    Response code_error(std::string message)
    {
        return {.status = 400, .body = json{{"error", "code_error"}, {"message", std::move(message)}}.dump()};
    }

#define ANTEIKU_TEMPLATE_COLUMNS                                                                                                                                            \
    "id, name, tick_rate, max_players, empty_close, lifetime, live_version, to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), mode, delivery, encryption, key_exchange, match_size, match_wait, players_open"
#define ANTEIKU_TIME(column) "to_char(" column " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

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
        int lifetime = static_cast<int>(anteiku::rooms::kDefaultLifetimeSeconds);
        anteiku::rooms::Connection connection;
        int match_size = 2;
        int match_wait = 10;
        bool players_open = false;
    };

    // How players reach the rooms of a template, the same choices as the settings of a module
    std::optional<Response> read_connection(const json &body, anteiku::rooms::Connection &connection)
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

        if (!anteiku::games::known_encryption(encryption))
        {
            return error_response(400, "invalid_encryption");
        }

        if (!anteiku::games::known_key_exchange(key_exchange))
        {
            return error_response(400, "invalid_key_exchange");
        }

        connection = {mode, delivery, encryption, key_exchange};

        return std::nullopt;
    }

    std::optional<Response> read_settings(const json &body, const anteiku::auth::Plan &plan, Settings &settings)
    {
        auto number = [&body](const char *name) -> std::optional<int64_t>
        {
            auto field = body.find(name);

            return field != body.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
        };

        if (auto rate = number("tickRate"))
        {
            if (std::ranges::find(anteiku::rooms::kTickRates, *rate) == anteiku::rooms::kTickRates.end())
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
            if (*players < 1 || *players > anteiku::rooms::kMaxPlayers)
            {
                return error_response(400, "invalid_max_players");
            }

            settings.max_players = static_cast<int>(*players);
        }

        if (body.contains("emptyClose"))
        {
            auto seconds = number("emptyClose");

            if (!body["emptyClose"].is_null() && (!seconds || *seconds < 1 || *seconds > anteiku::rooms::kMaxLifetimeSeconds))
            {
                return error_response(400, "invalid_empty_close");
            }

            settings.empty_close = seconds ? std::optional(static_cast<int>(*seconds)) : std::nullopt;
        }

        if (auto lifetime = number("lifetime"))
        {
            if (*lifetime < 10 || *lifetime > anteiku::rooms::kMaxLifetimeSeconds)
            {
                return error_response(400, "invalid_lifetime");
            }

            settings.lifetime = static_cast<int>(*lifetime);
        }

        if (auto size = number("matchSize"))
        {
            if (*size < 1 || *size > anteiku::rooms::kMaxPlayers)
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

        auto &database = anteiku::db::thread_connection();
        json templates = json::array();
        json open = json::array();
        json recent = json::array();

        for (const Row &row : database.query("SELECT " ANTEIKU_TEMPLATE_COLUMNS " FROM room_templates WHERE game_id = $1 ORDER BY name", {*game}))
        {
            templates.push_back(template_json(row));
        }

        constexpr const char *kRoomColumns = "SELECT id, template_name, node, region, tick_rate, players, " ANTEIKU_TIME("created_at") ", " ANTEIKU_TIME("closes_at") ", " ANTEIKU_TIME(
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

        for (json line : anteiku::logs::recent(database, "room", *game))
        {
            line["template"] = line["name"];
            line.erase("name");
            logs.push_back(std::move(line));
        }

        return {.body = json{{"templates", templates},
                             {"open", open},
                             {"recent", recent},
                             {"logs", logs},
                             {"tickRates", anteiku::rooms::kTickRates},
                             {"regions", anteiku::rooms::regions_of(database, *game)},
                             {"plan", plan_json(plan_of(database, *game))},
                             {"dollarsPerMegabyteMinute", anteiku::usage::kDollarsPerMegabyteMinute},
                             {"dollarsPerMillionTicks", anteiku::usage::kDollarsPerMillionTicks}}
                            .dump()};
    }

    Response panel_detail(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));
        std::string id = request.query_value("templateId");

        if (!game || !is_uuid(id))
        {
            return error_response(404, "template_not_found");
        }

        auto &database = anteiku::db::thread_connection();
        auto rows = database.query("SELECT " ANTEIKU_TEMPLATE_COLUMNS ", source FROM room_templates WHERE id = $1 AND game_id = $2", {id, *game});

        if (rows.empty())
        {
            return error_response(404, "template_not_found");
        }

        json item = template_json(rows.front());
        json versions = json::array();

        item["source"] = *rows.front()[15];

        for (const Row &row : database.query("SELECT version, " ANTEIKU_TIME("created_at") " FROM room_template_versions WHERE template_id = $1 ORDER BY version DESC", {id}))
        {
            versions.push_back({{"version", std::stoi(*row[0])}, {"createdAt", *row[1]}});
        }

        item["versions"] = versions;

        return {.body = json{{"template", item}, {"tickRates", anteiku::rooms::kTickRates}, {"plan", plan_json(plan_of(database, *game))}}.dump()};
    }

    struct PanelCall
    {
        json body;
        std::string game;
        std::string item; // The template
    };

    std::optional<Response> read_call(const Request &request, PanelCall &call, bool needs_template)
    {
        call.body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !call.body.is_object())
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

        if (!is_uuid(call.item) || anteiku::db::thread_connection().query("SELECT 1 FROM room_templates WHERE id = $1 AND game_id = $2", {call.item, call.game}).empty())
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

        if (name.size() > kMaxNameSize || !anteiku::data::valid_key(name))
        {
            return error_response(400, "invalid_name");
        }

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto &database = anteiku::db::thread_connection();
        auto plan = plan_of(database, call.game);
        Settings settings;

        settings.tick_rate = std::min(settings.tick_rate, plan.max_room_tick_rate);

        if (auto stop = read_settings(call.body, plan, settings))
        {
            return *stop;
        }

        if (std::stoi(*database.query("SELECT count(*) FROM room_templates WHERE game_id = $1", {call.game}).front()[0]) >= kMaxTemplatesInGame)
        {
            return error_response(403, "too_many_templates");
        }

        try
        {
            const auto &connection = settings.connection;
            auto rows = database.query("INSERT INTO room_templates (game_id, name, tick_rate, max_players, empty_close, lifetime, source, mode, delivery, encryption, key_exchange, "
                                       "match_size, match_wait, players_open) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12, $13, $14) RETURNING id",
                                       {call.game, name, std::to_string(settings.tick_rate), std::to_string(settings.max_players), optional_text(settings.empty_close),
                                        std::to_string(settings.lifetime), source, connection.mode, connection.delivery, connection.encryption, connection.key_exchange,
                                        std::to_string(settings.match_size), std::to_string(settings.match_wait), settings.players_open ? "true" : "false"});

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

        auto &database = anteiku::db::thread_connection();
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

        const auto &connection = settings.connection;

        database.query("UPDATE room_templates SET tick_rate = $2, max_players = $3, empty_close = $4, lifetime = $5, source = $6, mode = $7, delivery = $8, encryption = $9, "
                       "key_exchange = $10, match_size = $11, match_wait = $12, players_open = $13, updated_at = now() WHERE id = $1",
                       {call.item, std::to_string(settings.tick_rate), std::to_string(settings.max_players), optional_text(settings.empty_close), std::to_string(settings.lifetime), text,
                        connection.mode, connection.delivery, connection.encryption, connection.key_exchange, std::to_string(settings.match_size), std::to_string(settings.match_wait),
                        settings.players_open ? "true" : "false"});

        return {.body = "{}"};
    }

    // New rooms take the new code, the open ones finish with the code they started with
    Response put_live(Database &database, const PanelCall &call, const std::string &name, const std::string &source, std::optional<int> version)
    {
        auto compiled = anteiku::plugins::compile(source);

        if (!compiled.error.empty())
        {
            return code_error(compiled.error);
        }

        Draft draft;
        auto access = anteiku::players::find_access_by_id(database, call.game, "plugins");
        anteiku::plugins::LoopMachine machine(*access, name, compiled.bytecode, &draft);

        if (!machine.error().empty())
        {
            return code_error(machine.error());
        }

        int live = version.value_or(0);
        Transaction transaction(database);

        if (!version)
        {
            live = std::stoi(*database.query("SELECT COALESCE(max(version), 0) + 1 FROM room_template_versions WHERE template_id = $1", {call.item}).front()[0]);

            database.query("INSERT INTO room_template_versions (template_id, version, source) VALUES ($1, $2, $3)", {call.item, std::to_string(live), source});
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

        auto &database = anteiku::db::thread_connection();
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

        auto &database = anteiku::db::thread_connection();
        auto rows = database.query("SELECT t.name, v.source FROM room_template_versions v JOIN room_templates t ON t.id = v.template_id WHERE v.template_id = $1 AND v.version = $2",
                                   {call.item, std::to_string(version->get<int64_t>())});

        if (rows.empty())
        {
            return error_response(404, "version_not_found");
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

        anteiku::db::thread_connection().query("DELETE FROM room_templates WHERE id = $1", {call.item});

        return {.body = "{}"};
    }

    int open_status(const std::string &code)
    {
        return code == "template_not_found" || code == "player_not_found" ? 404
               : code == "too_many_rooms" || code == "region_not_allowed" || code == "players_cant_open" ? 403
               : code == "template_not_published" ? 409
               : code == "region_unavailable" ? 503
               : 400;
    }

    Response panel_open(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, false))
        {
            return *stop;
        }

        anteiku::rooms::Options options;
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

            if (!anteiku::data::storable(*data) || options.data.size() > anteiku::data::kMaxValueSize)
            {
                return error_response(400, "invalid_data");
            }
        }

        options.region = text_field(call.body, "region");

        auto room = anteiku::rooms::open(anteiku::db::thread_connection(), call.game, text_field(call.body, "template"), options);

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

        auto &database = anteiku::db::thread_connection();
        auto picked = json::parse(*database.query("SELECT array_to_json(room_regions)::text FROM games WHERE id = $1", {*game}).front()[0]);

        return {.body = json{{"selected", picked},
                             {"active", anteiku::rooms::regions_of(database, *game)},
                             {"available", anteiku::rooms::network::regions(database)},
                             {"home", anteiku::site::settings()->region},
                             {"max", plan_of(database, *game).max_room_regions}}
                            .dump()};
    }

    Response panel_save_regions(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, false))
        {
            return *stop;
        }

        auto &database = anteiku::db::thread_connection();
        auto given = call.body.find("regions");
        std::vector<std::string> regions;
        json known = anteiku::rooms::network::regions(database);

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

        if (static_cast<int>(regions.size()) > plan_of(database, call.game).max_room_regions)
        {
            return error_response(403, "too_many_regions");
        }

        database.query("UPDATE games SET room_regions = ARRAY(SELECT json_array_elements_text($2::json)) WHERE id = $1", {call.game, json(regions).dump()});

        return {.body = json{{"active", anteiku::rooms::regions_of(database, call.game)}}.dump()};
    }

    Response panel_close(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_call(request, call, false))
        {
            return *stop;
        }

        std::string room = text_field(call.body, "roomId");

        if (!is_uuid(room) || !anteiku::rooms::close(call.game, room, "panel"))
        {
            return error_response(404, "room_not_found");
        }

        return {.body = "{}"};
    }

    // The newest open room that a player was sent to, by code or by the one who opened it
    Response current_room(const GameAccess &access, const Player &player)
    {
        auto rows = anteiku::db::thread_connection().query("SELECT r.id FROM room_players p JOIN rooms r ON r.id = p.room_id WHERE p.player_id = $1 AND r.game_id = $2 AND r.open "
                                                           "ORDER BY p.added_at DESC LIMIT 5",
                                                           {player.id, access.game_id});

        for (const Row &row : rows)
        {
            if (auto room = anteiku::rooms::describe(access.game_id, *row[0]))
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

        auto entry = anteiku::rooms::join(access.game_id, room, player.id);

        if (!entry)
        {
            int status = entry.error() == "room_not_found" ? 404 : entry.error() == "room_full" ? 409 : entry.error() == "room_unavailable" ? 503 : 403;

            return error_response(status, entry.error());
        }

        json described = json::parse(anteiku::rooms::describe(access.game_id, room).value_or("null"));

        return {.body = json{{"ticket", entry->ticket}, {"url", entry->url}, {"room", described}, {"webtransport", entry->webtransport}}.dump()};
    }

    // A player looks for a room: it waits in the line of the template in a region until matching opens one for it
    Response match_room(const GameAccess &access, const Player &player, const json &params)
    {
        auto region = anteiku::rooms::matching::enter(anteiku::db::thread_connection(), access.game_id, player.id, text_field(params, "template"), text_field(params, "region"));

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

        body["waiting"] = anteiku::rooms::matching::waiting(access.game_id, player.id);

        return {.body = body.dump()};
    }

    // A template can let players open rooms themselves, in any region the game picked
    Response create_room(const GameAccess &access, const Player &player, const json &params)
    {
        auto &database = anteiku::db::thread_connection();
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

        anteiku::rooms::Options options;
        auto data = params.find("data");

        options.region = text_field(params, "region");

        if (data != params.end())
        {
            options.data = data->dump();

            if (!anteiku::data::storable(*data) || options.data.size() > anteiku::data::kMaxValueSize)
            {
                return error_response(400, "invalid_data");
            }
        }

        auto room = anteiku::rooms::open(database, access.game_id, name, options);

        if (!room)
        {
            return error_response(open_status(room.error()), room.error());
        }

        // The one who opened it finds it like a room code sent it to
        database.query("INSERT INTO room_players (room_id, player_id, invited) VALUES ($1, $2, false) ON CONFLICT DO NOTHING", {*room, player.id});

        return {.status = 201, .body = json{{"room", json::parse(anteiku::rooms::describe(access.game_id, *room).value_or("null"))}}.dump()};
    }

    // Open rooms a player can join, of a template or a region when it says so
    Response list_rooms(const GameAccess &access, const Player &player, const json &params)
    {
        std::string name = text_field(params, "template");
        std::string region = text_field(params, "region");
        json rooms = json::array();

        for (const Row &row : anteiku::db::thread_connection().query(
                 "SELECT r.id FROM rooms r LEFT JOIN room_templates t ON t.id = r.template_id WHERE r.game_id = $1 AND r.open AND ($2 = '' OR r.template_name = $2) "
                 "AND ($3 = '' OR r.region = $3) AND r.players < COALESCE(t.max_players, 1000) "
                 "AND (NOT EXISTS (SELECT 1 FROM room_players p WHERE p.room_id = r.id AND p.invited) OR EXISTS (SELECT 1 FROM room_players p WHERE p.room_id = r.id AND p.player_id = $4)) "
                 "ORDER BY r.created_at DESC LIMIT 50",
                 {access.game_id, name, region, player.id}))
        {
            if (auto room = anteiku::rooms::describe(access.game_id, *row[0]))
            {
                rooms.push_back(json::parse(*room));
            }
        }

        return {.body = json{{"rooms", rooms}}.dump()};
    }

    // The regions rooms of the game open in, with a server to ping so the SDK can find the nearest
    Response room_regions(const GameAccess &access)
    {
        auto &database = anteiku::db::thread_connection();
        auto allowed = anteiku::rooms::regions_of(database, access.game_id);
        json regions = json::array();

        for (json region : anteiku::rooms::network::regions(database))
        {
            if (std::ranges::find(allowed, region.value("name", std::string())) != allowed.end() && region.value("healthy", 0) > 0)
            {
                regions.push_back({{"name", region["name"]}, {"probe", region["probe"]}});
            }
        }

        return {.body = json{{"regions", regions}, {"default", allowed.front()}}.dump()};
    }

    Response http_call(const Request &request, std::string_view method)
    {
        json params = json::parse(request.body.empty() ? std::string_view("{}") : std::string_view(request.body), nullptr, false);

        if (!params.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = anteiku::players::request_access(request, "plugins");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = anteiku::players::check_gate(*access, request.peer); stop.status != 0)
        {
            return anteiku::players::name_protocol(std::move(stop), *access);
        }

        return anteiku::players::name_protocol(anteiku::rooms::client_call(*access, method, params, anteiku::players::request_token(request)), *access);
    }
} // namespace

/**
 * Run a call of a game client
 */
Response anteiku::rooms::client_call(const GameAccess &access, std::string_view method, const json &params, std::string_view token)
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
        return {.body = json{{"waiting", false}, {"was", anteiku::rooms::matching::leave(access.game_id, player.id)}}.dump()};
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
void anteiku::rooms::add_routes(Router &router, const core::Config &config, link::SessionTable &sessions)
{
    watch_sessions(sessions);

    auto add = [&router](const char *path, Response (*handler)(const Request &))
    {
        router.add("POST", path, handler, RouteMode::Blocking);
    };

    anteiku::players::add_client_route(router, "POST", "/api/rooms/join", [](const Request &request) { return http_call(request, "rooms.join"); });
    anteiku::players::add_client_route(router, "POST", "/api/rooms/current", [](const Request &request) { return http_call(request, "rooms.current"); });
    anteiku::players::add_client_route(router, "POST", "/api/rooms/match", [](const Request &request) { return http_call(request, "rooms.match"); });
    anteiku::players::add_client_route(router, "POST", "/api/rooms/cancel", [](const Request &request) { return http_call(request, "rooms.cancel"); });
    anteiku::players::add_client_route(router, "POST", "/api/rooms/create", [](const Request &request) { return http_call(request, "rooms.create"); });
    anteiku::players::add_client_route(router, "POST", "/api/rooms/list", [](const Request &request) { return http_call(request, "rooms.list"); });
    anteiku::players::add_client_route(router, "POST", "/api/rooms/regions", [](const Request &request) { return http_call(request, "rooms.regions"); });
    anteiku::players::add_client_route(router, "POST", "/api/rooms/link", [&config](const Request &request) { return open_link(config, request); });

    router.add("GET", "/api/game/rooms", [](const Request &request) { return panel_list(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/room-template", [](const Request &request) { return panel_detail(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/rooms/regions", [](const Request &request) { return panel_regions(request); }, RouteMode::Blocking);

    add("/api/game/rooms/templates/create", panel_create);
    add("/api/game/rooms/templates/save", panel_save);
    add("/api/game/rooms/templates/publish", panel_publish);
    add("/api/game/rooms/templates/rollback", panel_rollback);
    add("/api/game/rooms/templates/delete", panel_delete);
    add("/api/game/rooms/open", panel_open);
    add("/api/game/rooms/close", panel_close);
    add("/api/game/rooms/regions", panel_save_regions);

    anteiku::rooms::network::add_routes(router);
}
