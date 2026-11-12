#include "anteiku/usage/usage.hpp"

#include "anteiku/auth/plans.hpp"
#include "anteiku/auth/routes.hpp"
#include "anteiku/cache/cache.hpp"
#include "anteiku/games/modules.hpp"
#include "anteiku/loops/loops.hpp"
#include "anteiku/scylla/scylla.hpp"
#include "anteiku/site/site.hpp"
#include "anteiku/usage/cpu.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <cctype>
#include <string_view>
#include <utility>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using anteiku::usage::Meter;
using anteiku::usage::Traffic;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr double kGigabyte = 1000.0 * 1000.0 * 1000.0;
constexpr double kBytesInMegabyte = 1000.0 * 1000.0;
constexpr double kSecondsInMinute = 60.0;
constexpr double kReadDollarsPerGb = 0.10;
constexpr double kWriteDollarsPerGb = 0.20;
constexpr double kDollarsPerMillionRuns = 0.20; // Only runs above what the plan includes, code time is free
constexpr double kSecondsInDay = 24.0 * 60.0 * 60.0;

namespace
{
    // What an account used in a month, the things that cost money
    struct Month
    {
        double read = 0;
        double write = 0;
        double runs = 0;
        double downloads = 0;
        double loop_byte_seconds = 0;
    };

    struct Costs
    {
        double traffic = 0;
        double runs = 0;
        double loops = 0;
        double downloads = 0;

        double total() const
        {
            return traffic + runs + loops + downloads;
        }
    };

    Costs costs_of(const Month &month, int64_t included_runs)
    {
        return {month.read / kGigabyte * kReadDollarsPerGb + month.write / kGigabyte * kWriteDollarsPerGb,
                std::max(month.runs - static_cast<double>(included_runs), 0.0) / 1000000.0 * kDollarsPerMillionRuns,
                month.loop_byte_seconds / kBytesInMegabyte / kSecondsInMinute * anteiku::usage::kDollarsPerMegabyteMinute,
                month.downloads / kGigabyte * anteiku::usage::kFileDownloadDollarsPerGb};
    }

    // Every game of the account on this server, deleted ones too since their use stays on the bill
    // Running loops say how much memory they hold now
    Month local_month(Database &database, const std::string &account, int64_t &running_bytes)
    {
        Month month;

        for (const auto &row : database.query("SELECT g.id, COALESCE(t.read_bytes, 0), COALESCE(t.write_bytes, 0), COALESCE(p.runs, 0), "
                                              "COALESCE(f.download_bytes, 0), COALESCE(l.byte_seconds, 0) "
                                              "FROM games g "
                                              "LEFT JOIN realtime_usage t ON t.game_id = g.id AND t.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                              "LEFT JOIN plugin_usage p ON p.game_id = g.id AND p.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                              "LEFT JOIN loop_usage l ON l.game_id = g.id AND l.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                              "LEFT JOIN storage_usage f ON f.game_id = g.id AND f.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                              "WHERE g.owner_id = $1",
                                              {account}))
        {
            Traffic pending = anteiku::usage::meter().pending(*row[0]);

            month.read += static_cast<double>(std::stoll(*row[1]) + pending.read);
            month.write += static_cast<double>(std::stoll(*row[2]) + pending.write);
            month.runs += static_cast<double>(std::stoll(*row[3]) + pending.runs);
            month.downloads += static_cast<double>(std::stoll(*row[4]) + pending.file_downloads);
            month.loop_byte_seconds += static_cast<double>(std::stoll(*row[5]) + pending.loop_byte_seconds);
            running_bytes += anteiku::loops::live(*row[0]).memory;
        }

        return month;
    }

    // What the other servers of the network told ScyllaDB, a server alone has nobody to ask
    Month remote_month(const std::string &account, const std::string &month_name)
    {
        Month month;
        std::string self = anteiku::site::settings()->node_name;

        if (self.empty() || !anteiku::scylla::connected())
        {
            return month;
        }

        auto rows = anteiku::scylla::query("SELECT node, runs, read_bytes, write_bytes, download_bytes, loop_byte_seconds FROM monthly_usage WHERE account = ? AND month = ?",
                                           {anteiku::scylla::Uuid{account}, month_name});

        for (const auto &row : rows.value_or(anteiku::scylla::Rows{}))
        {
            if (*row[0] == self)
            {
                continue;
            }

            month.runs += static_cast<double>(std::stoll(row[1].value_or("0")));
            month.read += static_cast<double>(std::stoll(row[2].value_or("0")));
            month.write += static_cast<double>(std::stoll(row[3].value_or("0")));
            month.downloads += static_cast<double>(std::stoll(row[4].value_or("0")));
            month.loop_byte_seconds += static_cast<double>(std::stoll(row[5].value_or("0")));
        }

        return month;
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

    Response game_usage(const Request &request)
    {
        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string id = request.query_value("id");
        auto &database = anteiku::db::thread_connection();

        if (!is_uuid(id) || !anteiku::games::find_game(database, user->id, id))
        {
            return error_response(404, "game_not_found");
        }

        const auto row = database.query("SELECT COALESCE(s.data_bytes, 0), COALESCE(s.realtime_bytes, 0), u.storage_bytes, u.plan, "
                                        "COALESCE(t.read_bytes, 0), COALESCE(t.write_bytes, 0), to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM'), "
                                        "COALESCE(p.runs, 0), COALESCE(p.errors, 0), COALESCE(p.micros, 0), "
                                        "COALESCE(l.ticks, 0), COALESCE(l.errors, 0), COALESCE(l.micros, 0), COALESCE(l.byte_seconds, 0), "
                                        "COALESCE(s.file_bytes, 0), u.file_bytes, COALESCE(f.download_bytes, 0), COALESCE(f.upload_bytes, 0) "
                                        "FROM games g JOIN users u ON u.id = g.owner_id "
                                        "LEFT JOIN game_storage s ON s.game_id = g.id "
                                        "LEFT JOIN realtime_usage t ON t.game_id = g.id AND t.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                        "LEFT JOIN plugin_usage p ON p.game_id = g.id AND p.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                        "LEFT JOIN loop_usage l ON l.game_id = g.id AND l.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                        "LEFT JOIN storage_usage f ON f.game_id = g.id AND f.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "
                                        "WHERE g.id = $1",
                                        {id})
                             .front();

        Traffic pending = anteiku::usage::meter().pending(id);
        int64_t read = std::stoll(*row[4]) + pending.read;
        int64_t write = std::stoll(*row[5]) + pending.write;
        double read_cost = static_cast<double>(read) / kGigabyte * kReadDollarsPerGb;
        double write_cost = static_cast<double>(write) / kGigabyte * kWriteDollarsPerGb;
        int64_t runs = std::stoll(*row[7]) + pending.runs;
        int64_t included_runs = anteiku::auth::find_plan(*row[3])->included_runs;
        int64_t paid_runs = std::max<int64_t>(runs - included_runs, 0);

        int64_t downloads = std::stoll(*row[16]) + pending.file_downloads;
        double download_cost = static_cast<double>(downloads) / kGigabyte * anteiku::usage::kFileDownloadDollarsPerGb;

        double megabyte_minutes = static_cast<double>(std::stoll(*row[13]) + pending.loop_byte_seconds) / kBytesInMegabyte / kSecondsInMinute;

        anteiku::usage::AccountBytes account = anteiku::usage::account_totals(database, user->id);
        const auto plan = *anteiku::auth::find_plan(*row[3]);
        auto cache = anteiku::cache::game_usage(id);
        auto live = anteiku::loops::live(id);

        double paid_runs_cost = static_cast<double>(paid_runs) / 1000000.0 * kDollarsPerMillionRuns;
        double loop_cost = megabyte_minutes * anteiku::usage::kDollarsPerMegabyteMinute;
        double spent = read_cost + write_cost + paid_runs_cost + loop_cost + download_cost;

        // The bill is for the account: the plan and the use of every game on every server
        auto now = std::chrono::system_clock::now();
        auto today = std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(now));
        auto month_start = std::chrono::sys_days(today.year() / today.month() / 1);
        auto month_end = std::chrono::sys_days((today.year() / today.month() / 1) + std::chrono::months(1));
        double elapsed = std::chrono::duration<double>(now - month_start).count();
        double remaining = std::chrono::duration<double>(month_end - now).count();

        int64_t running_bytes = 0;
        Month here = local_month(database, user->id, running_bytes);
        Month elsewhere = remote_month(user->id, *row[6]);
        Month used = {here.read + elsewhere.read, here.write + elsewhere.write, here.runs + elsewhere.runs, here.downloads + elsewhere.downloads,
                      here.loop_byte_seconds + elsewhere.loop_byte_seconds};

        // The rest of the month goes at the pace of the month so far, the first day counts as a whole day so a quiet start doesn't explode
        // Loops of this server hold what they hold now until the end, the others only told how much they held so far
        double pace = remaining / std::max(elapsed, kSecondsInDay);
        auto ahead = [pace](double value) { return value + value * pace; };
        Month expected = {ahead(used.read), ahead(used.write), ahead(used.runs), ahead(used.downloads),
                          here.loop_byte_seconds + static_cast<double>(running_bytes) * remaining + ahead(elsewhere.loop_byte_seconds)};

        Costs spent_account = costs_of(used, plan.included_runs);
        Costs estimate = costs_of(expected, plan.included_runs);

        json body = {{"storage",
                      {{"playerData", std::stoll(*row[0])},
                       {"realtime", std::stoll(*row[1])},
                       {"files", std::stoll(*row[14])},
                       {"cache", cache.disk},
                       {"accountUsed", account.total()},
                       {"accountLimit", plan.storage_bytes},
                       {"plan", *row[3]}}},
                     {"live",
                      {{"loops", live.running},
                       {"loopMemory", live.memory},
                       {"cacheMemory", cache.memory},
                       {"cacheMemoryLimit", plan.cache_memory},
                       {"ticksPerSecond", live.ticks},
                       {"cpuPercent", anteiku::usage::cpu::percent(id)}, // Everything the game made the server do, loops are only a part
                       {"budgetPercent", plan.loop_budget_ms > 0 ? static_cast<double>(live.micros) / (plan.loop_budget_ms * 10.0) : 0.0}}},
                     {"bill",
                      {{"planDollars", plan.dollars},
                       {"gameDollars", spent},
                       {"spentDollars", spent_account.total()},
                       {"estimatedDollars", estimate.total()}, // Use only, the plan is shown on its own
                       {"estimate", {{"traffic", estimate.traffic}, {"runs", estimate.runs}, {"loops", estimate.loops}, {"downloads", estimate.downloads}}},
                       {"monthEnd", std::format("{:%F}", month_end - std::chrono::days(1))}}},
                     {"realtime",
                      {{"month", *row[6]},
                       {"readBytes", read},
                       {"writeBytes", write},
                       {"readDollars", read_cost},
                       {"writeDollars", write_cost},
                       {"totalDollars", read_cost + write_cost},
                       {"readDollarsPerGb", kReadDollarsPerGb},
                       {"writeDollarsPerGb", kWriteDollarsPerGb}}},
                     {"plugins",
                      {{"runs", runs},
                       {"includedRuns", included_runs},
                       {"paidRuns", paid_runs},
                       {"dollars", paid_runs_cost},
                       {"dollarsPerMillion", kDollarsPerMillionRuns},
                       {"errors", std::stoll(*row[8]) + pending.errors},
                       {"micros", std::stoll(*row[9]) + pending.micros}}},
                     {"loops",
                      {{"ticks", std::stoll(*row[10]) + pending.ticks},
                       {"errors", std::stoll(*row[11]) + pending.tick_errors},
                       {"micros", std::stoll(*row[12]) + pending.tick_micros},
                       {"megabyteMinutes", megabyte_minutes},
                       {"dollars", loop_cost},
                       {"dollarsPerMegabyteMinute", anteiku::usage::kDollarsPerMegabyteMinute}}},
                     {"files",
                      {{"gameBytes", std::stoll(*row[14])},
                       {"maxFileSize", plan.max_file_size},
                       {"downloadBytes", downloads},
                       {"uploadBytes", std::stoll(*row[17]) + pending.file_uploads},
                       {"dollars", download_cost},
                       {"dollarsPerGb", anteiku::usage::kFileDownloadDollarsPerGb}}}};

        return {.body = body.dump()};
    }
} // namespace

/**
 * Count bytes that went to game clients
 */
void Meter::add_read(const std::string &game_id, int64_t bytes)
{
    std::scoped_lock lock(mutex_);

    games_[game_id].read += bytes;
}

/**
 * Count bytes that were written
 */
void Meter::add_write(const std::string &game_id, int64_t bytes)
{
    std::scoped_lock lock(mutex_);

    games_[game_id].write += bytes;
}

/**
 * Count a run of a plugin
 */
void Meter::add_run(const std::string &game_id, bool failed, int64_t micros)
{
    std::scoped_lock lock(mutex_);
    Traffic &game = games_[game_id];

    game.runs++;
    game.errors += failed ? 1 : 0;
    game.micros += micros;
}

/**
 * Count a step of a loop
 */
void Meter::add_tick(const std::string &game_id, bool failed, int64_t micros)
{
    std::scoped_lock lock(mutex_);
    Traffic &game = games_[game_id];

    game.ticks++;
    game.tick_errors += failed ? 1 : 0;
    game.tick_micros += micros;
}

/**
 * Count bytes of files that game clients moved
 */
void Meter::add_files(const std::string &game_id, int64_t downloaded, int64_t uploaded)
{
    std::scoped_lock lock(mutex_);
    Traffic &game = games_[game_id];

    game.file_downloads += downloaded;
    game.file_uploads += uploaded;
}

/**
 * Count the memory that a loop held for some time
 */
void Meter::add_loop_memory(const std::string &game_id, int64_t byte_seconds)
{
    std::scoped_lock lock(mutex_);

    games_[game_id].loop_byte_seconds += byte_seconds;
}

/**
 * Get what isn't in the database yet
 */
Traffic Meter::pending(const std::string &game_id)
{
    std::scoped_lock lock(mutex_);

    auto game = games_.find(game_id);

    return game == games_.end() ? Traffic{} : game->second;
}

/**
 * Move the counts to the database
 */
void Meter::flush(Database &database)
{
    std::unordered_map<std::string, Traffic> games;

    {
        std::scoped_lock lock(mutex_);

        games = std::move(games_);
        games_.clear();
    }

    for (auto game = games.begin(); game != games.end(); game = games.erase(game))
    {
        try
        {
            // A game that was deleted since has nobody left to pay, it must not hold up the others
            database.query("INSERT INTO realtime_usage (game_id, month, read_bytes, write_bytes) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET read_bytes = realtime_usage.read_bytes + EXCLUDED.read_bytes, "
                           "write_bytes = realtime_usage.write_bytes + EXCLUDED.write_bytes",
                           {game->first, std::to_string(game->second.read), std::to_string(game->second.write)});

            database.query("INSERT INTO plugin_usage (game_id, month, runs, errors, micros) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint, $4::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs, "
                           "errors = plugin_usage.errors + EXCLUDED.errors, micros = plugin_usage.micros + EXCLUDED.micros",
                           {game->first, std::to_string(game->second.runs), std::to_string(game->second.errors), std::to_string(game->second.micros)});

            database.query("INSERT INTO loop_usage (game_id, month, ticks, errors, micros, byte_seconds) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint, $4::bigint, $5::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET ticks = loop_usage.ticks + EXCLUDED.ticks, "
                           "errors = loop_usage.errors + EXCLUDED.errors, micros = loop_usage.micros + EXCLUDED.micros, "
                           "byte_seconds = loop_usage.byte_seconds + EXCLUDED.byte_seconds",
                           {game->first, std::to_string(game->second.ticks), std::to_string(game->second.tick_errors), std::to_string(game->second.tick_micros), std::to_string(game->second.loop_byte_seconds)});

            database.query("INSERT INTO storage_usage (game_id, month, download_bytes, upload_bytes) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET download_bytes = storage_usage.download_bytes + EXCLUDED.download_bytes, "
                           "upload_bytes = storage_usage.upload_bytes + EXCLUDED.upload_bytes",
                           {game->first, std::to_string(game->second.file_downloads), std::to_string(game->second.file_uploads)});
        }
        catch (...)
        {
            // A money number must not get lost, what is left goes back in line
            std::scoped_lock lock(mutex_);

            for (; game != games.end(); ++game)
            {
                games_[game->first].read += game->second.read;
                games_[game->first].write += game->second.write;
                games_[game->first].runs += game->second.runs;
                games_[game->first].errors += game->second.errors;
                games_[game->first].micros += game->second.micros;
                games_[game->first].ticks += game->second.ticks;
                games_[game->first].tick_errors += game->second.tick_errors;
                games_[game->first].tick_micros += game->second.tick_micros;
                games_[game->first].loop_byte_seconds += game->second.loop_byte_seconds;
                games_[game->first].file_downloads += game->second.file_downloads;
                games_[game->first].file_uploads += game->second.file_uploads;
            }

            throw;
        }
    }
}

/**
 * Get the meter of this process
 */
Meter &anteiku::usage::meter()
{
    static Meter meter;

    return meter;
}

/**
 * Does a write fit the plan
 */
bool anteiku::usage::fits_plan(Database &database, const std::string &game_id, int64_t old_bytes, int64_t new_bytes)
{
    if (new_bytes <= old_bytes)
    {
        return true;
    }

    // The trigger of the write holds the row of the account, so nobody else can move this number now
    const auto row = database.query("SELECT u.storage_bytes + u.file_bytes, u.plan, u.id FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id}).front();

    return saves_fit(database, *row[2], *row[1], std::stoll(*row[0]));
}

/**
 * Add the route of /api/game/usage
 */
void anteiku::usage::add_routes(Router &router)
{
    router.add("GET", "/api/game/usage", [](const Request &request) { return game_usage(request); }, RouteMode::Blocking);
}
