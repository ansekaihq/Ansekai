#include "anteiku/plugins/routes.hpp"

#include "anteiku/auth/routes.hpp"
#include "anteiku/core/thread_pool.hpp"
#include "anteiku/data/data.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/games/modules.hpp"
#include "anteiku/games/routes.hpp"
#include "anteiku/players/routes.hpp"
#include "anteiku/plugins/vm.hpp"
#include "anteiku/realtime/routes.hpp"
#include "anteiku/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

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
using anteiku::plugins::Handler;
using anteiku::plugins::Outcome;
using anteiku::plugins::RunResult;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxSourceSize = 64 * 1024;
constexpr std::size_t kMaxNameSize = 64;
constexpr int kMaxPlugins = 50;
constexpr int kKeptVersions = 30;
constexpr int kKeptLogs = 500;
constexpr int kShownLogs = 100;
constexpr std::size_t kMaxCachedCode = 4096;
constexpr unsigned kBackgroundThreads = 4;
constexpr std::size_t kBackgroundQueue = 1024;

namespace
{
    // Which plugin a call lands in, the version says which code it means
    struct Target
    {
        std::string id;
        std::string name;
        int version = 0;
        bool public_call = false;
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

    json params_of(const json &body)
    {
        auto params = body.find("params");

        return params != body.end() && !params->is_null() ? *params : json::object();
    }

    // A published version never changes, so its bytecode never has to be made twice
    std::shared_ptr<const std::string> bytecode_of(Database &database, const Target &target)
    {
        static std::mutex mutex;
        static std::map<std::pair<std::string, int>, std::shared_ptr<const std::string>> cache;

        std::pair key(target.id, target.version);

        {
            std::scoped_lock lock(mutex);

            if (auto found = cache.find(key); found != cache.end())
            {
                return found->second;
            }
        }

        auto rows = database.query("SELECT source FROM plugin_versions WHERE plugin_id = $1 AND version = $2", {target.id, std::to_string(target.version)});

        if (rows.empty())
        {
            return nullptr;
        }

        auto compiled = anteiku::plugins::compile(*rows.front()[0]);

        if (!compiled.error.empty())
        {
            return nullptr;
        }

        auto bytecode = std::make_shared<const std::string>(std::move(compiled.bytecode));

        std::scoped_lock lock(mutex);

        if (cache.size() >= kMaxCachedCode)
        {
            cache.clear();
        }

        cache.insert_or_assign(key, bytecode);

        return bytecode;
    }

    // Goes in after the transaction, the logs of a failed run are the ones that matter
    void write_logs(Database &database, const std::string &game_id, const std::string &plugin, const RunResult &result)
    {
        bool crashed = result.outcome != Outcome::Done && result.outcome != Outcome::Failed;

        for (const std::string &line : result.logs)
        {
            database.query("INSERT INTO plugin_logs (game_id, plugin, message) VALUES ($1, $2, $3)", {game_id, plugin, line});
        }

        if (crashed)
        {
            database.query("INSERT INTO plugin_logs (game_id, plugin, failed, message) VALUES ($1, $2, true, $3)", {game_id, plugin, result.error});
        }

        if (crashed || !result.logs.empty())
        {
            database.query("DELETE FROM plugin_logs WHERE game_id = $1 AND id < "
                           "(SELECT id FROM plugin_logs WHERE game_id = $1 ORDER BY id DESC OFFSET $2 LIMIT 1)",
                           {game_id, std::to_string(kKeptLogs)});
        }
    }

    // One run is one transaction: everything it wrote stays or nothing does, and nobody hears about it before that
    RunResult execute(const GameAccess &access, const std::string &plugin, const std::string &bytecode, std::string kind, std::string name, json params,
                      std::optional<std::string> player, bool dry)
    {
        auto &database = anteiku::db::thread_connection();
        RunResult result;

        {
            Transaction transaction(database);
            anteiku::realtime::HeldChanges changes;

            result = anteiku::plugins::run({access, plugin, bytecode, std::move(kind), std::move(name), std::move(params), std::move(player)});

            if (result.outcome == Outcome::Done && !dry)
            {
                try
                {
                    transaction.commit();
                    changes.release();
                }
                catch (const DatabaseError &)
                {
                    result.outcome = Outcome::Crashed;
                    result.error = "the database refused the changes";
                }
            }
        }

        if (!dry)
        {
            write_logs(database, access.game_id, plugin, result);
            anteiku::usage::meter().add_run(access.game_id, result.outcome != Outcome::Done && result.outcome != Outcome::Failed, result.micros);
        }

        return result;
    }

    Response answer_of(const RunResult &result)
    {
        switch (result.outcome)
        {
        case Outcome::Done:
            return {.body = json{{"result", result.value}}.dump()};
        case Outcome::Failed:
            return error_response(422, result.code);
        case Outcome::TimedOut:
            return error_response(500, "plugin_timeout");
        case Outcome::OutOfMemory:
            return error_response(500, "plugin_out_of_memory");
        case Outcome::Crashed:
            break;
        }

        // Only the owner of the game sees the reason, in the logs
        return error_response(500, "plugin_error");
    }

    Response http_call(const Request &request)
    {
        json params = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !params.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = anteiku::players::request_access(request, "plugins");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        GameAccess effective = anteiku::plugins::call_access(*access, params);
        std::string lane = anteiku::plugins::lane_of(effective);

        // The client keeps the calls of a plugin with its own settings on their own road
        auto answer = [&effective, &lane](Response response)
        {
            if (!lane.empty())
            {
                response.headers.emplace_back("X-Anteiku-Lane", lane);
            }

            return anteiku::players::name_protocol(std::move(response), effective);
        };

        if (Response stop = anteiku::players::check_gate(effective, request.peer); stop.status != 0)
        {
            return answer(std::move(stop));
        }

        return answer(anteiku::plugins::client_call(effective, "plugins.call", params, anteiku::players::request_token(request)));
    }

    anteiku::core::ThreadPool &background()
    {
        static anteiku::core::ThreadPool pool(kBackgroundThreads, kBackgroundQueue);

        return pool;
    }

    void run_later(std::string game_id, Target target, std::string kind, std::string name, json params, std::optional<std::string> player)
    {
        // A full queue loses this run, a flood of sign ins must not grow it forever
        bool accepted = background().submit([game_id = std::move(game_id), target = std::move(target), kind = std::move(kind), name = std::move(name), params = std::move(params), player = std::move(player)]
        {
            try
            {
                auto &database = anteiku::db::thread_connection();
                auto access = anteiku::players::find_access_by_id(database, game_id, "plugins");
                auto bytecode = bytecode_of(database, target);

                if (access && bytecode)
                {
                    execute(*access, target.name, *bytecode, kind, name, params, player, false);
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "plugin run failed: " << error.what() << std::endl;
            }
        });

        if (!accepted)
        {
            std::cerr << "plugin queue is full" << std::endl;
        }
    }

    // The panel: everything starts with the owner of the game
    std::optional<std::string> panel_game(const Request &request, const std::string &game_id)
    {
        auto user = anteiku::auth::request_user(request);

        if (!user || !is_uuid(game_id) || !anteiku::games::find_game(anteiku::db::thread_connection(), user->id, game_id))
        {
            return std::nullopt;
        }

        return game_id;
    }

    json handlers_json(Database &database, const std::string &plugin_id)
    {
        json handlers = json::array();

        for (const Row &row : database.query("SELECT kind, name, public_call, COALESCE(every_seconds, 0) FROM plugin_handlers WHERE plugin_id = $1 ORDER BY kind, name", {plugin_id}))
        {
            handlers.push_back({{"kind", *row[0]}, {"name", *row[1]}, {"public", *row[2] == "t"}, {"everySeconds", std::stoi(*row[3])}});
        }

        return handlers;
    }

    json plugin_json(Database &database, const Row &row)
    {
        json plugin = {{"id", *row[0]}, {"name", *row[1]}, {"enabled", *row[2] == "t"}, {"updatedAt", *row[4]}, {"ownSettings", *row[5] == "t"}, {"handlers", handlers_json(database, *row[0])}};

        plugin["liveVersion"] = row[3] ? json(std::stoi(*row[3])) : json(nullptr);

        return plugin;
    }

#define ANTEIKU_PLUGIN_COLUMNS "id, name, enabled, live_version, to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), own_settings"

    Response panel_list(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        auto &database = anteiku::db::thread_connection();
        json plugins = json::array();

        for (const Row &row : database.query("SELECT " ANTEIKU_PLUGIN_COLUMNS " FROM plugins WHERE game_id = $1 ORDER BY name", {*game}))
        {
            plugins.push_back(plugin_json(database, row));
        }

        json logs = json::array();

        for (const Row &row : database.query("SELECT plugin, failed, message, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
                                             "FROM plugin_logs WHERE game_id = $1 ORDER BY id DESC LIMIT $2",
                                             {*game, std::to_string(kShownLogs)}))
        {
            logs.push_back({{"plugin", *row[0]}, {"failed", *row[1] == "t"}, {"message", *row[2]}, {"at", *row[3]}});
        }

        return {.body = json{{"plugins", plugins}, {"logs", logs}}.dump()};
    }

    Response panel_detail(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));
        std::string plugin_id = request.query_value("pluginId");

        if (!game || !is_uuid(plugin_id))
        {
            return error_response(404, "plugin_not_found");
        }

        auto &database = anteiku::db::thread_connection();
        auto rows = database.query("SELECT " ANTEIKU_PLUGIN_COLUMNS ", source FROM plugins WHERE id = $1 AND game_id = $2", {plugin_id, *game});

        if (rows.empty())
        {
            return error_response(404, "plugin_not_found");
        }

        json plugin = plugin_json(database, rows.front());
        json versions = json::array();

        plugin["source"] = *rows.front()[6];

        // A plugin that follows the module shows the settings of the module, so turning its own on starts from what is there
        plugin["webSdk"] = *database.query("SELECT 'web' = ANY(sdks) FROM games WHERE id = $1", {*game}).front()[0] == "t";
        plugin["settings"] = anteiku::games::module_json(anteiku::games::find_module(database, *game, plugin["ownSettings"].get<bool>() ? "plugin:" + plugin_id : "plugins"));

        for (const Row &row : database.query("SELECT version, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM plugin_versions WHERE plugin_id = $1 ORDER BY version DESC", {plugin_id}))
        {
            versions.push_back({{"version", std::stoi(*row[0])}, {"createdAt", *row[1]}});
        }

        plugin["versions"] = versions;

        return {.body = json{{"plugin", plugin}}.dump()};
    }

    // The request of a panel route that works on one plugin
    struct PanelCall
    {
        json body;
        std::string game;
        std::string plugin;
    };

    std::optional<Response> read_panel_call(const Request &request, PanelCall &call)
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
        call.plugin = text_field(call.body, "pluginId");

        if (!is_uuid(call.plugin) || anteiku::db::thread_connection().query("SELECT 1 FROM plugins WHERE id = $1 AND game_id = $2", {call.plugin, call.game}).empty())
        {
            return error_response(404, "plugin_not_found");
        }

        return std::nullopt;
    }

    Response code_error(std::string message)
    {
        return {.status = 400, .body = json{{"error", "code_error"}, {"message", std::move(message)}}.dump()};
    }

    Response panel_create(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(body, "gameId"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        std::string name = text_field(body, "name");
        std::string source = text_field(body, "source");

        if (name.size() > kMaxNameSize || !anteiku::data::valid_key(name))
        {
            return error_response(400, "invalid_name");
        }

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto &database = anteiku::db::thread_connection();

        if (std::stoi(*database.query("SELECT count(*) FROM plugins WHERE game_id = $1", {*game}).front()[0]) >= kMaxPlugins)
        {
            return error_response(403, "too_many_plugins");
        }

        try
        {
            auto rows = database.query("INSERT INTO plugins (game_id, name, source) VALUES ($1, $2, $3) RETURNING id", {*game, name, source});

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

    Response panel_save(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        std::string source = text_field(call.body, "source");

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        anteiku::db::thread_connection().query("UPDATE plugins SET source = $1, updated_at = now() WHERE id = $2", {source, call.plugin});

        return {.body = "{}"};
    }

    // Put a version live, a rollback and a publish are the same thing from here on
    Response put_live(Database &database, const std::string &game, const std::string &plugin, const std::string &name, const std::string &source, std::optional<int> version)
    {
        auto compiled = anteiku::plugins::compile(source);

        if (!compiled.error.empty())
        {
            return code_error(compiled.error);
        }

        auto inspection = anteiku::plugins::inspect(name, compiled.bytecode);

        if (!inspection.error.empty())
        {
            return code_error(inspection.error);
        }

        Transaction transaction(database);

        try
        {
            int live = version.value_or(0);

            if (!version)
            {
                live = std::stoi(*database.query("SELECT COALESCE(max(version), 0) + 1 FROM plugin_versions WHERE plugin_id = $1", {plugin}).front()[0]);

                database.query("INSERT INTO plugin_versions (plugin_id, version, source) VALUES ($1, $2, $3)", {plugin, std::to_string(live), source});
                database.query("DELETE FROM plugin_versions WHERE plugin_id = $1 AND version <= $2", {plugin, std::to_string(live - kKeptVersions)});
            }

            // A job keeps its turn, a new publish must not run the nightly reward again
            std::map<std::string, std::string> turns;

            for (const Row &row : database.query("SELECT name, next_run::text FROM plugin_handlers WHERE plugin_id = $1 AND kind = 'job'", {plugin}))
            {
                turns.emplace(*row[0], *row[1]);
            }

            database.query("DELETE FROM plugin_handlers WHERE plugin_id = $1", {plugin});

            for (const Handler &handler : inspection.handlers)
            {
                auto turn = turns.find(handler.name);
                anteiku::db::Value next = turn == turns.end() || handler.kind != "job" ? std::nullopt : anteiku::db::Value(turn->second);

                database.query("INSERT INTO plugin_handlers (plugin_id, game_id, kind, name, public_call, every_seconds, next_run) "
                               "VALUES ($1, $2, $3, $4, $5, $6::int, CASE WHEN $3 = 'job' THEN COALESCE($7::timestamptz, now() + $6::int * interval '1 second') END)",
                               {plugin, game, handler.kind, handler.name, handler.public_call ? "true" : "false",
                                handler.kind == "job" ? anteiku::db::Value(std::to_string(handler.every_seconds)) : std::nullopt, next});
            }

            database.query("UPDATE plugins SET live_version = $1, updated_at = now() WHERE id = $2", {std::to_string(live), plugin});
            transaction.commit();

            return {.body = json{{"liveVersion", live}, {"handlers", handlers_json(database, plugin)}}.dump()};
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }

            return error_response(409, "rpc_taken");
        }
    }

    Response panel_publish(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto &database = anteiku::db::thread_connection();
        const auto row = database.query("SELECT name, source FROM plugins WHERE id = $1", {call.plugin}).front();

        return put_live(database, call.game, call.plugin, *row[0], *row[1], std::nullopt);
    }

    Response panel_rollback(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto version = call.body.find("version");

        if (version == call.body.end() || !version->is_number_integer())
        {
            return error_response(400, "invalid_version");
        }

        auto &database = anteiku::db::thread_connection();
        auto rows = database.query("SELECT p.name, v.source FROM plugin_versions v JOIN plugins p ON p.id = v.plugin_id WHERE v.plugin_id = $1 AND v.version = $2",
                                   {call.plugin, std::to_string(version->get<int64_t>())});

        if (rows.empty())
        {
            return error_response(404, "version_not_found");
        }

        return put_live(database, call.game, call.plugin, *rows.front()[0], *rows.front()[1], version->get<int>());
    }

    Response panel_enable(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto enabled = call.body.find("enabled");

        if (enabled == call.body.end() || !enabled->is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        anteiku::db::thread_connection().query("UPDATE plugins SET enabled = $1 WHERE id = $2", {enabled->get<bool>() ? "true" : "false", call.plugin});

        return {.body = "{}"};
    }

    // Own settings start as a copy of the module, turning them off throws them away
    Response panel_settings(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto own = call.body.find("own");

        if (own == call.body.end() || !own->is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = anteiku::db::thread_connection();
        std::string key = "plugin:" + call.plugin;
        anteiku::db::Transaction transaction(database);

        database.query("DELETE FROM game_modules WHERE game_id = $1 AND module = $2", {call.game, key});

        if (own->get<bool>())
        {
            database.query("INSERT INTO game_modules (game_id, module, mode, delivery, encryption, key_exchange, limits, settings, sdk_access, exclusive_from) "
                           "SELECT game_id, $2, mode, delivery, encryption, key_exchange, limits, settings, sdk_access, exclusive_from FROM game_modules "
                           "WHERE game_id = $1 AND module = 'plugins'",
                           {call.game, key});
        }

        database.query("UPDATE plugins SET own_settings = $1 WHERE id = $2", {own->get<bool>() ? "true" : "false", call.plugin});
        transaction.commit();

        return {.body = json{{"settings", anteiku::games::module_json(anteiku::games::find_module(database, call.game, own->get<bool>() ? key : "plugins"))}}.dump()};
    }

    Response panel_delete(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        anteiku::db::thread_connection().query("DELETE FROM plugins WHERE id = $1", {call.plugin});

        return {.body = "{}"};
    }

    // Runs the text in the editor on real data and undoes everything, so a test can never break a game
    Response panel_test(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto &database = anteiku::db::thread_connection();
        std::string plugin = *database.query("SELECT name FROM plugins WHERE id = $1", {call.plugin}).front()[0];
        std::string source = text_field(call.body, "source");
        std::string name = text_field(call.body, "name");
        std::string kind = text_field(call.body, "kind");
        std::string player = text_field(call.body, "playerId");

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto compiled = anteiku::plugins::compile(source);

        if (!compiled.error.empty())
        {
            return code_error(compiled.error);
        }

        auto inspection = anteiku::plugins::inspect(plugin, compiled.bytecode);

        if (!inspection.error.empty())
        {
            return code_error(inspection.error);
        }

        if (!player.empty() && (!is_uuid(player) || database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player, call.game}).empty()))
        {
            return error_response(404, "player_not_found");
        }

        auto access = anteiku::players::find_access_by_id(database, call.game, "plugins");
        RunResult result = execute(*access, plugin, compiled.bytecode, kind.empty() ? "rpc" : kind, name, params_of(call.body), player.empty() ? std::nullopt : std::optional(player), true);

        const char *outcome = result.outcome == Outcome::Done ? "done" : result.outcome == Outcome::Failed ? "failed" : result.outcome == Outcome::TimedOut ? "timeout" : result.outcome == Outcome::OutOfMemory ? "memory" : "crashed";

        return {.body = json{{"outcome", outcome}, {"value", result.value}, {"code", result.code}, {"error", result.error}, {"logs", result.logs}, {"micros", result.micros}}.dump()};
    }
} // namespace

/**
 * Get the settings that a call of an rpc follows
 */
GameAccess anteiku::plugins::call_access(const GameAccess &general, const json &params)
{
    auto &database = anteiku::db::thread_connection();
    auto rows = database.query("SELECT p.id FROM plugin_handlers h JOIN plugins p ON p.id = h.plugin_id "
                               "WHERE h.game_id = $1 AND h.kind = 'rpc' AND h.name = $2 AND p.enabled AND p.own_settings",
                               {general.game_id, text_field(params, "name")});

    if (rows.empty())
    {
        return general;
    }

    return anteiku::players::find_access_by_id(database, general.game_id, "plugin:" + *rows.front()[0]).value_or(general);
}

/**
 * Tell a client that this call has its own road
 */
std::string anteiku::plugins::lane_of(const GameAccess &access)
{
    return anteiku::games::plugin_key(access.module) ? access.module : "";
}

/**
 * Run a call of a game client
 */
Response anteiku::plugins::client_call(const GameAccess &access, std::string_view method, const json &params, std::string_view token)
{
    if (method != "plugins.call")
    {
        return error_response(404, "unknown_method");
    }

    auto &database = anteiku::db::thread_connection();
    std::string name = text_field(params, "name");

    auto rows = database.query("SELECT p.id, p.name, p.live_version, h.public_call FROM plugin_handlers h JOIN plugins p ON p.id = h.plugin_id "
                               "WHERE h.game_id = $1 AND h.kind = 'rpc' AND h.name = $2 AND p.enabled",
                               {access.game_id, name});

    if (rows.empty())
    {
        return error_response(404, "rpc_not_found");
    }

    const Row &row = rows.front();
    Target target{*row[0], *row[1], std::stoi(*row[2]), *row[3] == "t"};
    std::optional<std::string> player_id;

    if (!token.empty() || !target.public_call)
    {
        Player player;

        switch (anteiku::players::session_player(database, access.game_id, token, player))
        {
        case SessionState::Missing:
            return error_response(401, "not_signed_in");
        case SessionState::Expired:
            return error_response(401, "token_expired");
        case SessionState::Active:
            player_id = player.id;
            break;
        }
    }

    auto bytecode = bytecode_of(database, target);

    if (!bytecode)
    {
        return error_response(500, "plugin_error");
    }

    return answer_of(execute(access, target.name, *bytecode, "rpc", name, params_of(params), player_id, false));
}

/**
 * Tell the plugins of a game about an event
 */
void anteiku::plugins::fire(const std::string &game_id, const std::string &hook, const std::string &player_id)
{
    auto rows = anteiku::db::thread_connection().query("SELECT p.id, p.name, p.live_version FROM plugin_handlers h JOIN plugins p ON p.id = h.plugin_id "
                                                       "WHERE h.game_id = $1 AND h.kind = 'hook' AND h.name = $2 AND p.enabled",
                                                       {game_id, hook});

    for (const Row &row : rows)
    {
        run_later(game_id, {*row[0], *row[1], std::stoi(*row[2]), false}, "hook", hook, json{{"player", player_id}}, player_id);
    }
}

/**
 * Start the jobs whose time came
 */
void anteiku::plugins::run_due_jobs()
{
    // The turn moves before the run, a server that dies here misses one run instead of paying a reward twice
    auto rows = anteiku::db::thread_connection().query("UPDATE plugin_handlers h SET next_run = now() + every_seconds * interval '1 second' "
                                                       "FROM plugins p WHERE p.id = h.plugin_id AND h.kind = 'job' AND h.next_run <= now() AND p.enabled "
                                                       "RETURNING h.game_id, p.id, p.name, p.live_version, h.name");

    for (const Row &row : rows)
    {
        run_later(*row[0], {*row[1], *row[2], std::stoi(*row[3]), false}, "job", *row[4], json::object(), std::nullopt);
    }
}

/**
 * Add the routes of /api/plugins and /api/game/plugins
 */
void anteiku::plugins::add_routes(Router &router)
{
    anteiku::players::add_client_route(router, "POST", "/api/plugins/call", [](const Request &request) { return http_call(request); });

    auto add = [&router](const char *path, Response (*handler)(const Request &))
    {
        router.add("POST", path, handler, RouteMode::Blocking);
    };

    router.add("GET", "/api/game/plugins", [](const Request &request) { return panel_list(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/plugin", [](const Request &request) { return panel_detail(request); }, RouteMode::Blocking);

    add("/api/game/plugins/create", panel_create);
    add("/api/game/plugins/save", panel_save);
    add("/api/game/plugins/publish", panel_publish);
    add("/api/game/plugins/rollback", panel_rollback);
    add("/api/game/plugins/enable", panel_enable);
    add("/api/game/plugins/delete", panel_delete);
    add("/api/game/plugins/settings", panel_settings);
    add("/api/game/plugins/test", panel_test);
}
