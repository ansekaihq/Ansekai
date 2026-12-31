#include "ansekai/usage/usage.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/costs.hpp"
#include "ansekai/usage/cpu.hpp"
#include "ansekai/usage/shared.hpp"
#include "ansekai/metrics/metrics.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <optional>
#include <cctype>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::usage::kDollarsPerMillionRuns;
using ansekai::usage::kReadDollarsPerGb;
using ansekai::usage::kWriteDollarsPerGb;
using ansekai::usage::Life;
using ansekai::usage::Measured;
using ansekai::usage::Meter;
using ansekai::usage::Told;
using ansekai::usage::Traffic;
using ansekai::usage::Use;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr double kGigabyte = 1000.0 * 1000.0 * 1000.0;
constexpr double kBytesInMegabyte = 1000.0 * 1000.0;
constexpr double kSecondsInMinute = 60.0;
constexpr double kSecondsInDay = 24.0 * 60.0 * 60.0;

namespace
{
    using Month = Use; // What a game or an account used in a month, the things that cost money

    // Plugins pay for runs above the plan, CPU and memory, loops for memory, CPU and ticks
    struct Costs
    {
        double traffic = 0;
        double downloads = 0;
        double runs = 0;
        double plugin_cpu = 0;
        double plugin_memory = 0;
        double loop_memory = 0;
        double loop_cpu = 0;
        double ticks = 0;
        double mails = 0;

        double plugins() const
        {
            return runs + plugin_cpu + plugin_memory;
        }

        double loops() const
        {
            return loop_memory + loop_cpu + ticks;
        }

        double total() const
        {
            return traffic + downloads + plugins() + loops() + mails;
        }
    };

    // What loops of this server do now, they keep doing it in an estimate
    struct Running
    {
        double bytes = 0;
        double ticks = 0;  // In a second
        double micros = 0; // Of code in a second
    };

    double megabyte_minutes(double byte_seconds)
    {
        return byte_seconds / kBytesInMegabyte / kSecondsInMinute;
    }

    Costs costs_of(const Month &month, int64_t included_runs)
    {
        Costs costs;

        costs.traffic = month.read / kGigabyte * kReadDollarsPerGb + month.write / kGigabyte * kWriteDollarsPerGb;
        costs.downloads = month.downloads / kGigabyte * ansekai::usage::kFileDownloadDollarsPerGb;
        costs.runs = std::max(month.runs - static_cast<double>(included_runs), 0.0) / 1000000.0 * kDollarsPerMillionRuns;
        costs.plugin_cpu = month.plugin_cpu_micros / 1000000.0 * ansekai::usage::kDollarsPerCpuSecond;
        costs.plugin_memory = megabyte_minutes(month.plugin_byte_seconds) * ansekai::usage::kDollarsPerMegabyteMinute;
        costs.loop_memory = megabyte_minutes(month.loop_byte_seconds) * ansekai::usage::kDollarsPerMegabyteMinute;
        costs.loop_cpu = month.loop_cpu_micros / 1000000.0 * ansekai::usage::kDollarsPerCpuSecond;
        costs.ticks = month.ticks / 1000000.0 * ansekai::usage::kDollarsPerMillionTicks;
        costs.mails = month.mails / 1000.0 * ansekai::usage::kDollarsPerThousandMails;

        return costs;
    }

    // The columns that local_month and the usage of one game read, after the id of the game
    #define ANSEKAI_MONTH_COLUMNS "COALESCE(t.read_bytes, 0), COALESCE(t.write_bytes, 0), COALESCE(f.download_bytes, 0), COALESCE(p.runs, 0), " \
                                  "COALESCE(p.cpu_micros, 0), COALESCE(p.byte_seconds, 0), COALESCE(l.ticks, 0), COALESCE(l.cpu_micros, 0), COALESCE(l.byte_seconds, 0), " \
                                  "COALESCE(m.mails, 0)"

    #define ANSEKAI_MONTH_JOINS "LEFT JOIN realtime_usage t ON t.game_id = g.id AND t.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date " \
                                "LEFT JOIN plugin_usage p ON p.game_id = g.id AND p.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date " \
                                "LEFT JOIN loop_usage l ON l.game_id = g.id AND l.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date " \
                                "LEFT JOIN storage_usage f ON f.game_id = g.id AND f.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date " \
                                "LEFT JOIN mail_usage m ON m.game_id = g.id AND m.month = date_trunc('month', now() AT TIME ZONE 'UTC')::date "

    // The same joins for a month that is over, the first day of it is $2
    #define ANSEKAI_CLOSED_MONTH_JOINS "LEFT JOIN realtime_usage t ON t.game_id = g.id AND t.month = $2::date " \
                                       "LEFT JOIN plugin_usage p ON p.game_id = g.id AND p.month = $2::date " \
                                       "LEFT JOIN loop_usage l ON l.game_id = g.id AND l.month = $2::date " \
                                       "LEFT JOIN storage_usage f ON f.game_id = g.id AND f.month = $2::date " \
                                       "LEFT JOIN mail_usage m ON m.game_id = g.id AND m.month = $2::date "

    // The month of one game from the columns above that start at first, with what is still in the meter
    Month month_from(const ansekai::db::Row &row, std::size_t first, const Traffic &pending)
    {
        auto at = [&row, first](std::size_t index) { return static_cast<double>(std::stoll(*row[first + index])); };

        return {at(0) + static_cast<double>(pending.read),
                at(1) + static_cast<double>(pending.write),
                at(2) + static_cast<double>(pending.file_downloads),
                at(3) + static_cast<double>(pending.runs),
                at(4) + static_cast<double>(pending.cpu_micros),
                at(5) + static_cast<double>(pending.run_byte_seconds),
                at(6) + static_cast<double>(pending.ticks),
                at(7) + static_cast<double>(pending.tick_cpu_micros),
                at(8) + static_cast<double>(pending.loop_byte_seconds),
                at(9) + static_cast<double>(pending.mails)};
    }

    // Every game of the account on this server, deleted ones too since their use stays on the bill
    Month local_month(Database &database, const std::string &account, Running &running)
    {
        Month month;

        for (const auto &row : database.query("SELECT g.id, " ANSEKAI_MONTH_COLUMNS " FROM games g " ANSEKAI_MONTH_JOINS "WHERE g.owner_id = $1", {account}))
        {
            auto live = ansekai::loops::live(*row[0]);

            month = month + month_from(row, 1, ansekai::usage::meter().pending(*row[0]));
            running.bytes += static_cast<double>(live.memory);
            running.ticks += static_cast<double>(live.ticks);
            running.micros += static_cast<double>(live.micros);
        }

        return month;
    }

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // What the other servers of the network told of accounts in a month, a server alone has nobody to ask
    Measured remote(const std::vector<std::string> &accounts, const std::string &month_name, bool for_bill = false)
    {
        using ansekai::usage::shared::from_before;
        using ansekai::usage::shared::number;

        Measured measured;
        std::string self = ansekai::site::settings()->node_name;

        if (self.empty() || accounts.empty() || !ansekai::usage::shared::ready())
        {
            measured.whole = self.empty() || accounts.empty() || !ansekai::usage::shared::shares();
            return measured;
        }

        // Before the rows: a build that gossip tells while they are read counts from the next time on
        auto known_builds = ansekai::usage::shared::known_builds();
        auto heard = ansekai::usage::shared::heard(accounts, month_name, for_bill);

        if (!heard)
        {
            measured.whole = false;
        }

        if (heard)
        {
            for (const auto &[account, servers] : *heard)
            {
                for (const auto &[name, row] : servers)
                {
                    measured.accounts[account][name] = {ansekai::usage::use_from(row.numbers), static_cast<int64_t>(number(row.numbers, "at")), row.ended ? Life::Ended : Life::Present, row.joined,
                                                        row.joined == 0 || known_builds.contains(name), {}, row.at_most};
                }
            }
        }

        // Servers from before signed rows, until they are updated. They only know ScyllaDB
        if (ansekai::usage::shared::over_main() || !ansekai::usage::shared::any_before())
        {
            return measured;
        }

        for (const std::string &account : accounts)
        {
            std::vector<ansekai::scylla::Value> key = {ansekai::scylla::Uuid{account}, month_name};
            auto counts = ansekai::scylla::query("SELECT node, runs, read_bytes, write_bytes, download_bytes, loop_byte_seconds, updated_at FROM monthly_usage WHERE account = ? AND month = ?", key);
            auto compute = ansekai::scylla::query("SELECT node, ticks, loop_cpu_micros, plugin_cpu_micros, plugin_byte_seconds, updated_at FROM monthly_compute WHERE account = ? AND month = ?", key);
            std::map<std::string, Told> old; // Each server has a row in both tables

            measured.whole = measured.whole && counts && compute;

            // Each row by its own time: one of the two may be from the server that had this name before, an account that runs no code writes only the other
            auto add = [&old, &self](const std::string &name, const Month &use, const std::optional<std::string> &at)
            {
                if (name != self && from_before(name, number(at)))
                {
                    Told &told = old[name];

                    told.use = told.use + use;
                    told.at = std::max(told.at, static_cast<int64_t>(number(at)));
                }
            };

            if (counts)
            {
                for (const auto &row : *counts)
                {
                    add(*row[0], Month{.read = number(row[2]), .write = number(row[3]), .downloads = number(row[4]), .runs = number(row[1]), .loop_byte_seconds = number(row[5])}, row[6]);
                }
            }

            if (compute)
            {
                for (const auto &row : *compute)
                {
                    add(*row[0], Month{.plugin_cpu_micros = number(row[3]), .plugin_byte_seconds = number(row[4]), .ticks = number(row[1]), .loop_cpu_micros = number(row[2])}, row[5]);
                }
            }

            // A server that went back to such a build still has the signed row it wrote last. Both say everything it counted this month, so one never comes on
            // top of the other. A signed row of a membership that is over is no part of what the server counts now
            for (const auto &[name, told] : old)
            {
                Told &known = measured.accounts[account][name];

                bool sure = known_builds.contains(name);

                known = known.life == Life::Present ? Told{known.use.most(told.use), std::max(known.at, told.at), Life::Present, known.joined, sure,
                                                           told.at > known.at ? std::optional<Use>(known.use) : std::nullopt}
                                                    : told;
                known.sure = sure;
            }
        }

        return measured;
    }

    Month remote_month(const std::string &account, const std::string &month_name)
    {
        Month month;

        Measured measured = remote({account}, month_name);

        for (const auto &[name, told] : measured.accounts[account])
        {
            month = month + told.use;
        }

        return month;
    }

    // The servers whose use counts as extra: all outside the free regions of the account, the first each of its games picked and where it lives.
    // This server's own use is never extra
    std::set<std::string> paid_servers(Database &database, const std::string &account, const std::string &month)
    {
        std::set<std::string> free = {ansekai::site::settings()->region};
        std::set<std::string> paid;

        // A deleted game counts for the months it was there, one made and deleted within a week was no game and frees no region
        for (const auto &row : database.query("SELECT COALESCE(g.room_regions[1], ''), COALESCE(m.region, '') FROM games g LEFT JOIN network_members m ON m.name = g.home WHERE g.owner_id = $1 "
                                              "AND (g.deleted_at IS NULL OR (g.deleted_at >= to_date($2 || '-01', 'YYYY-MM-DD') AND g.deleted_at - g.created_at >= interval '7 days'))",
                                              {account, month}))
        {
            free.insert(*row[0]);
            free.insert(*row[1]);
        }

        for (const auto &row : database.query("SELECT name, region FROM network_members"))
        {
            if (!free.contains(*row[1]))
            {
                paid.insert(*row[0]);
            }
        }

        paid.erase(ansekai::site::settings()->node_name);

        return paid;
    }

    Response game_usage(const Request &request)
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

        auto held = ansekai::usage::meter().hold_flush();
        const auto row = database.query("SELECT COALESCE(s.data_bytes, 0), COALESCE(s.realtime_bytes, 0), COALESCE(s.file_bytes, 0), u.plan, "
                                        "to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM'), COALESCE(p.errors, 0), COALESCE(p.micros, 0), "
                                        "COALESCE(l.errors, 0), COALESCE(l.micros, 0), COALESCE(f.upload_bytes, 0), " ANSEKAI_MONTH_COLUMNS " "
                                        "FROM games g JOIN users u ON u.id = g.owner_id "
                                        "LEFT JOIN game_storage s ON s.game_id = g.id " ANSEKAI_MONTH_JOINS
                                        "WHERE g.id = $1",
                                        {id})
                             .front();

        const auto plan = ansekai::auth::plan_or_free(*row[3]);
        Traffic pending = ansekai::usage::meter().pending(id);
        held.unlock();
        Month game = month_from(row, 10, pending);
        Costs spent = costs_of(game, plan.included_runs);

        ansekai::usage::AccountBytes account = ansekai::usage::account_totals(database, user->id);
        auto cache = ansekai::cache::game_usage(id);
        auto live = ansekai::loops::live(id);

        // The bill is for the account: the plan and the use of every game on every server
        auto now = std::chrono::system_clock::now();
        auto today = std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(now));
        auto month_start = std::chrono::sys_days(today.year() / today.month() / 1);
        auto month_end = std::chrono::sys_days((today.year() / today.month() / 1) + std::chrono::months(1));
        double elapsed = std::chrono::duration<double>(now - month_start).count();
        double remaining = std::chrono::duration<double>(month_end - now).count();

        Running running;
        Month here = local_month(database, user->id, running);
        Month elsewhere = remote_month(user->id, *row[4]);
        Month used = here + elsewhere;

        // The rest of the month goes at the pace of the month so far, the first day counts as a whole day so a quiet start doesn't explode
        // Loops of this server keep doing what they do now until the end, the others only told how much they did so far
        double pace = remaining / std::max(elapsed, kSecondsInDay);
        auto ahead = [pace](double value) { return value + value * pace; };
        Month expected = {ahead(used.read),
                          ahead(used.write),
                          ahead(used.downloads),
                          ahead(used.runs),
                          ahead(used.plugin_cpu_micros),
                          ahead(used.plugin_byte_seconds),
                          here.ticks + running.ticks * remaining + ahead(elsewhere.ticks),
                          here.loop_cpu_micros + running.micros * remaining + ahead(elsewhere.loop_cpu_micros),
                          here.loop_byte_seconds + running.bytes * remaining + ahead(elsewhere.loop_byte_seconds),
                          ahead(used.mails)};

        Costs spent_account = costs_of(used, plan.included_runs);
        Costs estimate = costs_of(expected, plan.included_runs);

        auto content = database.query("SELECT content_bytes FROM game_storage WHERE game_id = $1", {id});
        json body = {{"storage",
                      {{"playerData", std::stoll(*row[0])},
                       {"realtime", std::stoll(*row[1])},
                       {"content", content.empty() ? 0 : std::stoll(*content.front()[0])},
                       {"files", std::stoll(*row[2])},
                       {"cache", cache.disk},
                       {"accountUsed", account.total()},
                       {"accountLimit", plan.storage_bytes},
                       {"plan", plan.id}}},
                     {"live",
                      {{"loops", live.running},
                       {"loopMemory", live.memory},
                       {"cacheMemory", cache.memory},
                       {"cacheMemoryLimit", plan.cache_memory},
                       {"ticksPerSecond", live.ticks},
                       {"cpuPercent", ansekai::usage::cpu::percent(id)}, // Everything the game made the server do, loops are only a part
                       {"budgetPercent", plan.loop_budget_ms > 0 ? static_cast<double>(live.micros) / (plan.loop_budget_ms * 10.0) : 0.0}}},
                     {"bill",
                      {{"planDollars", static_cast<double>(plan.cents) / 100.0},
                       {"gameDollars", spent.total()},
                       {"spentDollars", spent_account.total()},
                       {"estimatedDollars", estimate.total()}, // Use only, the plan is shown on its own
                       {"estimate", {{"traffic", estimate.traffic}, {"plugins", estimate.plugins()}, {"loops", estimate.loops()}, {"downloads", estimate.downloads}, {"mails", estimate.mails}}},
                       {"monthEnd", std::format("{:%F}", month_end - std::chrono::days(1))}}},
                     {"prices",
                      {{"cpuSecond", ansekai::usage::kDollarsPerCpuSecond},
                       {"megabyteMinute", ansekai::usage::kDollarsPerMegabyteMinute},
                       {"millionTicks", ansekai::usage::kDollarsPerMillionTicks},
                       {"millionRuns", kDollarsPerMillionRuns},
                       {"thousandMails", ansekai::usage::kDollarsPerThousandMails}}},
                     {"realtime",
                      {{"month", *row[4]},
                       {"readBytes", game.read},
                       {"writeBytes", game.write},
                       {"readDollars", game.read / kGigabyte * kReadDollarsPerGb},
                       {"writeDollars", game.write / kGigabyte * kWriteDollarsPerGb},
                       {"totalDollars", spent.traffic},
                       {"readDollarsPerGb", kReadDollarsPerGb},
                       {"writeDollarsPerGb", kWriteDollarsPerGb}}},
                     {"plugins",
                      {{"runs", game.runs},
                       {"includedRuns", plan.included_runs},
                       {"paidRuns", std::max(game.runs - static_cast<double>(plan.included_runs), 0.0)},
                       {"runDollars", spent.runs},
                       {"cpuSeconds", game.plugin_cpu_micros / 1000000.0},
                       {"cpuDollars", spent.plugin_cpu},
                       {"megabyteMinutes", megabyte_minutes(game.plugin_byte_seconds)},
                       {"memoryDollars", spent.plugin_memory},
                       {"dollars", spent.plugins()},
                       {"dollarsPerMillion", kDollarsPerMillionRuns},
                       {"errors", std::stoll(*row[5]) + pending.errors},
                       {"micros", std::stoll(*row[6]) + pending.micros}}},
                     {"loops",
                      {{"ticks", game.ticks},
                       {"tickDollars", spent.ticks},
                       {"cpuSeconds", game.loop_cpu_micros / 1000000.0},
                       {"cpuDollars", spent.loop_cpu},
                       {"megabyteMinutes", megabyte_minutes(game.loop_byte_seconds)},
                       {"memoryDollars", spent.loop_memory},
                       {"dollars", spent.loops()},
                       {"dollarsPerMegabyteMinute", ansekai::usage::kDollarsPerMegabyteMinute},
                       {"errors", std::stoll(*row[7]) + pending.tick_errors},
                       {"micros", std::stoll(*row[8]) + pending.tick_micros}}},
                     {"files",
                      {{"gameBytes", std::stoll(*row[2])},
                       {"maxFileSize", plan.max_file_size},
                       {"downloadBytes", game.downloads},
                       {"uploadBytes", std::stoll(*row[9]) + pending.file_uploads},
                       {"dollars", spent.downloads},
                       {"dollarsPerGb", ansekai::usage::kFileDownloadDollarsPerGb}}},
                     {"mails", {{"count", game.mails}, {"dollars", spent.mails}}}};

        return {.body = body.dump()};
    }
} // namespace

/**
 * Count bytes that went to game clients
 */
void Meter::add_read(const std::string &game_id, int64_t bytes)
{
    ansekai::metrics::game_bytes(game_id, bytes, 0);
    std::scoped_lock lock(mutex_);

    games_[game_id].read += bytes;
}

/**
 * Count bytes that were written
 */
void Meter::add_write(const std::string &game_id, int64_t bytes)
{
    ansekai::metrics::game_bytes(game_id, 0, bytes);
    std::scoped_lock lock(mutex_);

    games_[game_id].write += bytes;
}

/**
 * Count a run of a plugin
 */
void Meter::add_run(const std::string &game_id, bool failed, int64_t micros, int64_t cpu_micros, int64_t byte_seconds)
{
    ansekai::metrics::game_run(game_id, failed);
    std::scoped_lock lock(mutex_);
    Traffic &game = games_[game_id];

    game.runs++;
    game.errors += failed ? 1 : 0;
    game.micros += micros;
    game.cpu_micros += cpu_micros;
    game.run_byte_seconds += byte_seconds;
}

/**
 * Count a step of a loop
 */
void Meter::add_tick(const std::string &game_id, bool failed, int64_t micros, int64_t cpu_micros, bool counted, bool room)
{
    std::scoped_lock lock(mutex_);
    Traffic &game = games_[game_id];

    game.ticks += counted ? 1 : 0;
    game.tick_errors += failed ? 1 : 0;
    game.tick_micros += micros;
    game.tick_cpu_micros += cpu_micros;
    game.room_ticks += room && counted ? 1 : 0;
    game.room_cpu_micros += room ? cpu_micros : 0;
}

/**
 * Count ticks of a room on another server
 */
void Meter::add_ticks(const std::string &game_id, int64_t ticks, int64_t errors, int64_t micros, int64_t cpu_micros)
{
    std::scoped_lock lock(mutex_);
    Traffic &game = games_[game_id];

    game.ticks += ticks;
    game.tick_errors += errors;
    game.tick_micros += micros;
    game.tick_cpu_micros += cpu_micros;
    game.room_ticks += ticks;
    game.room_cpu_micros += cpu_micros;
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
 * Count a mail over an address of ours
 */
void Meter::add_mail(const std::string &game_id)
{
    std::scoped_lock lock(mutex_);

    games_[game_id].mails++;
}

/**
 * Count the memory that a loop or a room held for some time
 */
void Meter::add_loop_memory(const std::string &game_id, int64_t byte_seconds, bool room)
{
    std::scoped_lock lock(mutex_);
    Traffic &game = games_[game_id];

    game.loop_byte_seconds += byte_seconds;
    game.room_byte_seconds += room ? byte_seconds : 0;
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
std::unique_lock<std::mutex> Meter::hold_flush()
{
    return std::unique_lock(flush_mutex_);
}

void Meter::flush(Database &database)
{
    std::scoped_lock flushing(flush_mutex_);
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
            // All counts of a game land together, a failure halfway would count the first ones again when they go back in line
            ansekai::db::Transaction transaction(database);

            // A game that was deleted since has nobody left to pay, it must not hold up the others
            database.query("INSERT INTO realtime_usage (game_id, month, read_bytes, write_bytes) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET read_bytes = realtime_usage.read_bytes + EXCLUDED.read_bytes, "
                           "write_bytes = realtime_usage.write_bytes + EXCLUDED.write_bytes",
                           {game->first, std::to_string(game->second.read), std::to_string(game->second.write)});

            database.query("INSERT INTO plugin_usage (game_id, month, runs, errors, micros, cpu_micros, byte_seconds) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint, $4::bigint, $5::bigint, $6::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET runs = plugin_usage.runs + EXCLUDED.runs, "
                           "errors = plugin_usage.errors + EXCLUDED.errors, micros = plugin_usage.micros + EXCLUDED.micros, "
                           "cpu_micros = plugin_usage.cpu_micros + EXCLUDED.cpu_micros, byte_seconds = plugin_usage.byte_seconds + EXCLUDED.byte_seconds",
                           {game->first, std::to_string(game->second.runs), std::to_string(game->second.errors), std::to_string(game->second.micros),
                            std::to_string(game->second.cpu_micros), std::to_string(game->second.run_byte_seconds)});

            database.query("INSERT INTO loop_usage (game_id, month, ticks, errors, micros, byte_seconds, cpu_micros) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint, $4::bigint, $5::bigint, $6::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET ticks = loop_usage.ticks + EXCLUDED.ticks, "
                           "errors = loop_usage.errors + EXCLUDED.errors, micros = loop_usage.micros + EXCLUDED.micros, "
                           "byte_seconds = loop_usage.byte_seconds + EXCLUDED.byte_seconds, cpu_micros = loop_usage.cpu_micros + EXCLUDED.cpu_micros",
                           {game->first, std::to_string(game->second.ticks), std::to_string(game->second.tick_errors), std::to_string(game->second.tick_micros),
                            std::to_string(game->second.loop_byte_seconds), std::to_string(game->second.tick_cpu_micros)});

            database.query("INSERT INTO storage_usage (game_id, month, download_bytes, upload_bytes) "
                           "SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint FROM games WHERE id = $1 "
                           "ON CONFLICT (game_id, month) DO UPDATE SET download_bytes = storage_usage.download_bytes + EXCLUDED.download_bytes, "
                           "upload_bytes = storage_usage.upload_bytes + EXCLUDED.upload_bytes",
                           {game->first, std::to_string(game->second.file_downloads), std::to_string(game->second.file_uploads)});

            // Few games send any
            if (game->second.mails > 0)
            {
                database.query("INSERT INTO mail_usage (game_id, month, mails) SELECT id, date_trunc('month', now() AT TIME ZONE 'UTC')::date, $2::bigint FROM games WHERE id = $1 "
                               "ON CONFLICT (game_id, month) DO UPDATE SET mails = mail_usage.mails + EXCLUDED.mails",
                               {game->first, std::to_string(game->second.mails)});
            }

            ansekai::usage::costs::add_day(database, game->first, game->second);
            transaction.commit();
        }
        catch (...)
        {
            // A money number must not get lost, what is left goes back in line
            std::scoped_lock lock(mutex_);

            for (; game != games.end(); ++game)
            {
                Traffic &kept = games_[game->first];

                kept.read += game->second.read;
                kept.write += game->second.write;
                kept.runs += game->second.runs;
                kept.errors += game->second.errors;
                kept.micros += game->second.micros;
                kept.cpu_micros += game->second.cpu_micros;
                kept.run_byte_seconds += game->second.run_byte_seconds;
                kept.ticks += game->second.ticks;
                kept.tick_errors += game->second.tick_errors;
                kept.tick_micros += game->second.tick_micros;
                kept.tick_cpu_micros += game->second.tick_cpu_micros;
                kept.loop_byte_seconds += game->second.loop_byte_seconds;
                kept.room_ticks += game->second.room_ticks;
                kept.room_cpu_micros += game->second.room_cpu_micros;
                kept.room_byte_seconds += game->second.room_byte_seconds;
                kept.file_downloads += game->second.file_downloads;
                kept.file_uploads += game->second.file_uploads;
                kept.mails += game->second.mails;
            }

            throw;
        }
    }
}

/**
 * Get the meter of this process
 */
Meter &ansekai::usage::meter()
{
    static Meter meter;

    return meter;
}

Use Use::operator+(const Use &other) const
{
    return with(other, [](double one, double two) { return one + two; });
}

Use Use::above(const Use &other) const
{
    return with(other, [](double one, double two) { return std::max(one - two, 0.0); });
}

Use Use::most(const Use &other) const
{
    return with(other, [](double one, double two) { return std::max(one, two); });
}

bool Use::any() const
{
    return *this != Use{};
}

/**
 * Use as JSON, with the names the servers tell it by
 */
json ansekai::usage::use_json(const Use &use)
{
    return {{"readBytes", use.read}, {"writeBytes", use.write}, {"downloadBytes", use.downloads}, {"runs", use.runs}, {"pluginCpuMicros", use.plugin_cpu_micros},
            {"pluginByteSeconds", use.plugin_byte_seconds}, {"ticks", use.ticks}, {"loopCpuMicros", use.loop_cpu_micros}, {"loopByteSeconds", use.loop_byte_seconds},
            {"mails", use.mails}};
}

Use ansekai::usage::use_from(const json &numbers)
{
    using ansekai::usage::shared::number;

    return {number(numbers, "readBytes"), number(numbers, "writeBytes"), number(numbers, "downloadBytes"), number(numbers, "runs"), number(numbers, "pluginCpuMicros"),
            number(numbers, "pluginByteSeconds"), number(numbers, "ticks"), number(numbers, "loopCpuMicros"), number(numbers, "loopByteSeconds"), number(numbers, "mails")};
}

/**
 * What use costs alone
 */
double ansekai::usage::dollars_of(const Use &use)
{
    return costs_of(use, 0).total();
}

/**
 * What accounts used on each server
 */
Measured ansekai::usage::measure(Database &database, const std::vector<std::string> &accounts, const std::string &month)
{
    Measured measured = remote(accounts, month, true);
    std::string self = ansekai::site::settings()->node_name;
    auto member = database.query("SELECT (extract(epoch FROM joined_at) * 1000)::bigint FROM network_members WHERE name = $1", {self});
    int64_t joined = member.empty() ? 0 : std::stoll(*member.front()[0]);
    bool running = *database.query("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')").front()[0] == month;
    std::string list = "{";

    for (const std::string &account : accounts)
    {
        list += (list.size() > 1 ? "," : "") + account;
    }

    auto held = ansekai::usage::meter().hold_flush();

    // The clock before the numbers: what is used while they are read belongs to the next time
    int64_t at = now_ms();

    for (const auto &row : database.query("SELECT g.id, " ANSEKAI_MONTH_COLUMNS ", g.owner_id FROM games g " ANSEKAI_CLOSED_MONTH_JOINS "WHERE g.owner_id = ANY($1::uuid[])",
                                          {list + "}", month + "-01"}))
    {
        Month game = month_from(row, 1, running ? ansekai::usage::meter().pending(*row[0]) : Traffic{});

        if (game.any())
        {
            Told &told = measured.accounts[*row[11]][self];

            told = {told.use + game, at, Life::Present, joined, true};
        }
    }

    return measured;
}

/**
 * Until when the other servers told everything
 */
std::optional<std::map<std::string, int64_t>> ansekai::usage::told_until()
{
    std::map<std::string, int64_t> until;

    if (ansekai::site::settings()->node_name.empty() || !ansekai::usage::shared::shares())
    {
        return until;
    }

    auto heard = ansekai::usage::shared::ready() ? ansekai::usage::shared::heard({ansekai::usage::shared::kEverybody}, ansekai::usage::shared::kTold, true) : std::nullopt;

    if (!heard)
    {
        return std::nullopt;
    }

    // Nobody told anything of a time that didn't come yet: use from while payments are off would look like use of now
    auto now = static_cast<double>(now_ms());

    for (const auto &[name, row] : (*heard)[ansekai::usage::shared::kEverybody])
    {
        until[name] = static_cast<int64_t>(std::min({ansekai::usage::shared::number(row.numbers, "until"), ansekai::usage::shared::number(row.numbers, "at"), now}));
    }

    return until;
}

/**
 * What use costs
 */
double ansekai::usage::price_of(Database &database, const std::string &account, const std::string &month, const std::map<std::string, Use> &servers, int64_t included_runs,
                                double multiplier)
{
    std::set<std::string> paid = multiplier > 1 ? paid_servers(database, account, month) : std::set<std::string>{};
    Month base;
    Month extra;

    for (const auto &[name, use] : servers)
    {
        Month &into = paid.contains(name) ? extra : base;

        into = into + use;
    }

    return costs_of(base, included_runs).total() + costs_of(extra, 0).total() * multiplier;
}

/**
 * What each game used
 */
std::map<std::string, Use> ansekai::usage::use_by_game(Database &database, const std::string &account, const std::string &month)
{
    std::map<std::string, Use> games;
    bool running = *database.query("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')").front()[0] == month;

    // Deleted games too, their use stays on the bill; the meter only holds the month that runs
    for (const auto &row : database.query("SELECT g.id, " ANSEKAI_MONTH_COLUMNS " FROM games g " ANSEKAI_CLOSED_MONTH_JOINS "WHERE g.owner_id = $1", {account, month + "-01"}))
    {
        games.emplace(*row[0], month_from(row, 1, running ? ansekai::usage::meter().pending(*row[0]) : Traffic{}));
    }

    return games;
}

/**
 * What the use of a month cost
 */
ansekai::usage::MonthSpend ansekai::usage::month_spend(Database &database, const std::string &account, const std::string &month, int64_t included_runs, double multiplier,
                                                       const std::set<std::string> &left_out)
{
    MonthSpend spend;
    Month used;
    std::string self = ansekai::site::settings()->node_name;
    auto held = ansekai::usage::meter().hold_flush();

    for (const auto &[id, game] : use_by_game(database, account, month))
    {
        used = used + game;
        spend.games[id] = costs_of(game, 0).total();
    }

    held.unlock();

    std::map<std::string, Use> servers = {{self, used}};

    Measured measured = remote({account}, month);

    for (const auto &[name, told] : measured.accounts[account])
    {
        servers[name] = told.use;
    }

    std::erase_if(servers, [&](const auto &item) { return left_out.contains(item.first); });
    spend.total = price_of(database, account, month, servers, included_runs, multiplier);

    return spend;
}

/**
 * Does a write fit the plan
 */
bool ansekai::usage::fits_plan(Database &database, const std::string &game_id, int64_t old_bytes, int64_t new_bytes)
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
void ansekai::usage::add_routes(Router &router)
{
    router.add("GET", "/api/game/usage", [](const Request &request) { return game_usage(request); }, RouteMode::Blocking);
}
