#include "ansekai/metrics/metrics.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/realtime/hub.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

/**
 * Usings
 */
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;
using Clock = std::chrono::system_clock;

/**
 * Constants
 */
constexpr std::size_t kBuckets = 15;
constexpr std::array<double, kBuckets> kBucketMs = {0.25, 0.5, 1, 2.5, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000}; // The last bucket holds the rest
constexpr int kMinutesKept = 48 * 60;   // Points of a minute for two days
constexpr int kHoursKept = 90 * 24;     // Points of an hour for three months
constexpr std::size_t kMaxGames = 10000; // Games counted in one minute, more would be a flood of keys and wait for the next

namespace
{
    // How a number of a minute becomes the number of an hour
    enum class Fold
    {
        Sum,
        Average,
        Max
    };

    const std::vector<std::pair<std::string, Fold>> kServerKeys = {
        {"requests", Fold::Sum},   {"errors", Fold::Sum},       {"clientErrors", Fold::Sum}, {"p50", Fold::Average},     {"p95", Fold::Max},
        {"p99", Fold::Max},        {"queries", Fold::Sum},      {"queryFailed", Fold::Sum},  {"queryMs", Fold::Average}, {"cpu", Fold::Average},
        {"memory", Fold::Max},     {"fds", Fold::Max},          {"threads", Fold::Max},      {"disk", Fold::Max},        {"connections", Fold::Max},
        {"rooms", Fold::Max},      {"roomPlayers", Fold::Max},  {"ticks", Fold::Sum},        {"lateTicks", Fold::Sum},   {"tickP95", Fold::Max},
        {"runs", Fold::Sum},       {"runErrors", Fold::Sum},    {"roomSent", Fold::Sum},     {"roomReceived", Fold::Sum}};

    const std::vector<std::pair<std::string, Fold>> kGameKeys = {
        {"calls", Fold::Sum}, {"refused", Fold::Sum},     {"errors", Fold::Sum},      {"runs", Fold::Sum},        {"ticks", Fold::Sum},       {"lateTicks", Fold::Sum},
        {"read", Fold::Sum},  {"written", Fold::Sum},     {"connections", Fold::Max}, {"rooms", Fold::Max},       {"roomPlayers", Fold::Max},
        {"roomSent", Fold::Sum}, {"roomReceived", Fold::Sum}};

    // Counts of times in buckets, the same bounds as the histogram of Prometheus
    struct Histogram
    {
        std::array<std::atomic<uint64_t>, kBuckets + 1> counts{};
        std::atomic<uint64_t> micros{0};

        void add(std::chrono::microseconds took)
        {
            double ms = static_cast<double>(took.count()) / 1000.0;
            std::size_t bucket = std::upper_bound(kBucketMs.begin(), kBucketMs.end(), ms, [](double value, double bound) { return value <= bound; }) - kBucketMs.begin();

            counts[std::min(bucket, kBuckets)]++;
            micros += static_cast<uint64_t>(std::max<int64_t>(0, took.count()));
        }

        std::array<uint64_t, kBuckets + 1> read() const
        {
            std::array<uint64_t, kBuckets + 1> values{};

            for (std::size_t index = 0; index <= kBuckets; index++)
            {
                values[index] = counts[index].load();
            }

            return values;
        }
    };

    // A quantile of a minute from the counts of its buckets, the upper bound of the bucket it falls in
    double quantile(const std::array<uint64_t, kBuckets + 1> &counts, double share)
    {
        uint64_t total = 0;

        for (uint64_t count : counts)
        {
            total += count;
        }

        if (total == 0)
        {
            return 0;
        }

        uint64_t wanted = static_cast<uint64_t>(std::ceil(share * static_cast<double>(total)));
        uint64_t seen = 0;

        for (std::size_t index = 0; index <= kBuckets; index++)
        {
            seen += counts[index];

            if (seen >= wanted)
            {
                return index < kBuckets ? kBucketMs[index] : kBucketMs.back() * 2;
            }
        }

        return kBucketMs.back() * 2;
    }

    struct GameCounts
    {
        int64_t calls = 0;
        int64_t refused = 0;
        int64_t errors = 0;
        int64_t runs = 0;
        int64_t ticks = 0;
        int64_t late_ticks = 0;
        int64_t read = 0;
        int64_t written = 0;
        int64_t room_sent = 0; // To the players of its rooms, wherever they run
        int64_t room_received = 0;
    };

    // Counts since the start, Prometheus wants them so; a minute is the difference to the last one
    Histogram request_times;
    Histogram tick_times;
    std::atomic<uint64_t> requests{0};
    std::atomic<uint64_t> server_errors{0};
    std::atomic<uint64_t> client_errors{0};
    std::atomic<uint64_t> queries{0};
    std::atomic<uint64_t> failed_queries{0};
    std::atomic<uint64_t> query_micros{0};
    std::atomic<uint64_t> ticks{0};
    std::atomic<uint64_t> late_ticks{0};
    std::atomic<uint64_t> runs{0};
    std::atomic<uint64_t> run_errors{0};
    std::atomic<uint64_t> room_sent{0}; // Of the rooms here, added each minute when the rooms give their counts
    std::atomic<uint64_t> room_received{0};

    std::mutex games_mutex;
    std::unordered_map<std::string, GameCounts> games;

    std::chrono::seconds minute(60);
    std::filesystem::path disk_folder = "storage";
    std::string token; // Of a Prometheus that isn't on this machine

    GameCounts &game(const std::string &game_id)
    {
        return games[game_id];
    }

    template <typename Change>
    void count_game(const std::string &game_id, Change change)
    {
        if (game_id.empty())
        {
            return;
        }

        std::scoped_lock lock(games_mutex);

        if (games.size() < kMaxGames || games.contains(game_id))
        {
            change(game(game_id));
        }
    }

    // What the process holds now, read from /proc
    struct Process
    {
        double cpu_seconds = 0;
        int64_t memory = 0;
        int64_t fds = 0;
        int64_t threads = 0;
    };

    Process process()
    {
        Process now;
        std::ifstream stat("/proc/self/stat");
        std::string text((std::istreambuf_iterator<char>(stat)), std::istreambuf_iterator<char>());
        std::size_t close = text.rfind(')');

        // The name of the program is in parentheses and may hold spaces, the fields after it are plain
        if (close != std::string::npos)
        {
            std::istringstream fields(text.substr(close + 2));
            std::vector<std::string> parts{std::istream_iterator<std::string>(fields), std::istream_iterator<std::string>()};
            double ticks_per_second = static_cast<double>(sysconf(_SC_CLK_TCK));

            // State is the third field of the line, so utime, stime and threads are 14, 15 and 20
            if (parts.size() > 17 && ticks_per_second > 0)
            {
                now.cpu_seconds = (std::stod(parts[11]) + std::stod(parts[12])) / ticks_per_second;
                now.threads = std::stoll(parts[17]);
            }
        }

        std::ifstream statm("/proc/self/statm");
        int64_t pages = 0;
        int64_t resident = 0;

        if (statm >> pages >> resident)
        {
            now.memory = resident * sysconf(_SC_PAGESIZE);
        }

        std::error_code error;

        for ([[maybe_unused]] const auto &entry : std::filesystem::directory_iterator("/proc/self/fd", error))
        {
            now.fds++;
        }

        return now;
    }

    double disk_used()
    {
        std::error_code error;
        auto space = std::filesystem::space(disk_folder, error);

        return error || space.capacity == 0 ? 0 : 100.0 * (1.0 - static_cast<double>(space.available) / static_cast<double>(space.capacity));
    }

    bool is_uuid(std::string_view text)
    {
        return text.size() == 36 && std::ranges::all_of(text, [](char letter) { return std::isxdigit(static_cast<unsigned char>(letter)) || letter == '-'; });
    }

    // The games of this server with live connections and rooms
    struct Live
    {
        int64_t connections = 0;
        int64_t rooms = 0;
        int64_t room_players = 0;
    };

    std::unordered_map<std::string, Live> live_games()
    {
        std::unordered_map<std::string, Live> live;

        // A socket of a room has a key of its room and player, its player counts with the room
        for (const auto &[game_id, open] : ansekai::realtime::hub().open_by_game())
        {
            if (is_uuid(game_id))
            {
                live[game_id].connections = open;
            }
        }

        for (const auto &[game_id, count] : ansekai::rooms::counts_here())
        {
            live[game_id].rooms = count.rooms;
            live[game_id].room_players = count.players;
        }

        return live;
    }

    // What the last point saw, so this one is the difference
    struct Last
    {
        uint64_t requests = 0, server_errors = 0, client_errors = 0, queries = 0, failed_queries = 0, query_micros = 0, ticks = 0, late_ticks = 0, runs = 0,
                 run_errors = 0;
        std::array<uint64_t, kBuckets + 1> request_buckets{};
        std::array<uint64_t, kBuckets + 1> tick_buckets{};
        double cpu_seconds = 0;
        std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now();
    };

    std::array<uint64_t, kBuckets + 1> minus(const std::array<uint64_t, kBuckets + 1> &now, const std::array<uint64_t, kBuckets + 1> &before)
    {
        std::array<uint64_t, kBuckets + 1> difference{};

        for (std::size_t index = 0; index <= kBuckets; index++)
        {
            difference[index] = now[index] - before[index];
        }

        return difference;
    }

    double rounded(double value)
    {
        return std::round(value * 100) / 100;
    }

    json server_point(Last &last, const std::unordered_map<std::string, Live> &live, const ansekai::rooms::Bytes &room_bytes)
    {
        auto steady = std::chrono::steady_clock::now();
        auto request_buckets = request_times.read();
        auto tick_buckets = tick_times.read();
        Process now = process();
        double seconds = std::max(0.001, std::chrono::duration<double>(steady - last.at).count());
        double cores = std::max(1u, std::thread::hardware_concurrency());
        Live total;

        for (const auto &[game_id, game] : live)
        {
            total.rooms += game.rooms;
            total.room_players += game.room_players;
        }

        auto difference = [](uint64_t now_value, uint64_t &before) { return static_cast<int64_t>(now_value - std::exchange(before, now_value)); };
        auto request_minute = minus(request_buckets, last.request_buckets);
        auto tick_minute = minus(tick_buckets, last.tick_buckets);
        int64_t minute_queries = difference(queries.load(), last.queries);
        int64_t minute_query_micros = difference(query_micros.load(), last.query_micros);

        json point = {{"requests", difference(requests.load(), last.requests)},
                      {"errors", difference(server_errors.load(), last.server_errors)},
                      {"clientErrors", difference(client_errors.load(), last.client_errors)},
                      {"p50", quantile(request_minute, 0.5)},
                      {"p95", quantile(request_minute, 0.95)},
                      {"p99", quantile(request_minute, 0.99)},
                      {"queries", minute_queries},
                      {"queryFailed", difference(failed_queries.load(), last.failed_queries)},
                      {"queryMs", minute_queries == 0 ? 0 : rounded(static_cast<double>(minute_query_micros) / 1000.0 / static_cast<double>(minute_queries))},
                      {"cpu", rounded(100.0 * std::max(0.0, now.cpu_seconds - last.cpu_seconds) / seconds / cores)},
                      {"memory", now.memory},
                      {"fds", now.fds},
                      {"threads", now.threads},
                      {"disk", rounded(disk_used())},
                      {"connections", ansekai::realtime::hub().open()},
                      {"rooms", total.rooms},
                      {"roomPlayers", total.room_players},
                      {"ticks", difference(ticks.load(), last.ticks)},
                      {"lateTicks", difference(late_ticks.load(), last.late_ticks)},
                      {"tickP95", quantile(tick_minute, 0.95)},
                      {"runs", difference(runs.load(), last.runs)},
                      {"runErrors", difference(run_errors.load(), last.run_errors)},
                      {"roomSent", room_bytes.sent},
                      {"roomReceived", room_bytes.received}};

        last.request_buckets = request_buckets;
        last.tick_buckets = tick_buckets;
        last.cpu_seconds = now.cpu_seconds;
        last.at = steady;

        return point;
    }

    std::string timestamp(Clock::time_point at)
    {
        return std::to_string(std::chrono::duration_cast<std::chrono::seconds>(at.time_since_epoch()).count());
    }

    // A point of a minute: the server, and each game that did something or has someone on it
    void take(Last &last, Clock::time_point at)
    {
        auto live = live_games();
        auto room_bytes = ansekai::rooms::take_bytes();
        json point = server_point(last, live, room_bytes);
        std::unordered_map<std::string, GameCounts> counted;

        room_sent += static_cast<uint64_t>(room_bytes.sent);
        room_received += static_cast<uint64_t>(room_bytes.received);

        {
            std::scoped_lock lock(games_mutex);

            for (const auto &[game_id, both] : room_bytes.games)
            {
                if (games.size() < kMaxGames || games.contains(game_id))
                {
                    games[game_id].room_sent += both.sent;
                    games[game_id].room_received += both.received;
                }
            }

            counted.swap(games);
        }

        auto &database = ansekai::db::thread_connection();
        std::string when = timestamp(at);
        std::string resolution = std::to_string(minute.count());

        database.query("INSERT INTO metric_server (resolution, at, values) VALUES ($1, to_timestamp($2), $3::jsonb) "
                       "ON CONFLICT (resolution, at) DO UPDATE SET values = EXCLUDED.values",
                       {resolution, when, point.dump()});

        std::map<std::string, json> game_points;

        for (const auto &[game_id, counts] : counted)
        {
            game_points[game_id] = {{"calls", counts.calls},         {"refused", counts.refused}, {"errors", counts.errors}, {"runs", counts.runs},
                                    {"ticks", counts.ticks},         {"lateTicks", counts.late_ticks}, {"read", counts.read}, {"written", counts.written},
                                    {"connections", 0},              {"rooms", 0},                   {"roomPlayers", 0},
                                    {"roomSent", counts.room_sent}, {"roomReceived", counts.room_received}};
        }

        // Rooms of the games here that run on other servers, as their last beats told; only the game counts them, they aren't this server's
        auto remote = database.query("SELECT game_id::text, count(*), COALESCE(sum(players), 0) FROM rooms WHERE open AND node <> $1 AND node <> '' AND "
                                     "beat_at > now() - interval '30 seconds' GROUP BY game_id",
                                     {ansekai::site::settings()->node_name});

        for (const auto &row : remote)
        {
            live[*row[0]].rooms += std::stoll(*row[1]);
            live[*row[0]].room_players += std::stoll(*row[2]);
        }

        for (const auto &[game_id, game] : live)
        {
            auto &game_point = game_points[game_id];

            if (game_point.is_null())
            {
                game_point = {{"calls", 0}, {"refused", 0}, {"errors", 0}, {"runs", 0}, {"ticks", 0}, {"lateTicks", 0}, {"read", 0}, {"written", 0},
                              {"roomSent", 0}, {"roomReceived", 0}};
            }

            game_point["connections"] = game.connections;
            game_point["rooms"] = game.rooms;
            game_point["roomPlayers"] = game.room_players;
        }

        // A game that was deleted meanwhile has no row to point at, its numbers go with it; one that fails doesn't take the others
        for (const auto &[game_id, game_point] : game_points)
        {
            if (!is_uuid(game_id))
            {
                continue;
            }

            database.query("INSERT INTO metric_games (game_id, resolution, at, values) SELECT $1::uuid, $2, to_timestamp($3), $4::jsonb "
                           "WHERE EXISTS (SELECT 1 FROM games WHERE id = $1::uuid) "
                           "ON CONFLICT (game_id, resolution, at) DO UPDATE SET values = EXCLUDED.values",
                           {game_id, resolution, when, game_point.dump()});
        }
    }

    json fold(const std::vector<json> &points, const std::vector<std::pair<std::string, Fold>> &keys)
    {
        json result = json::object();

        for (const auto &[key, how] : keys)
        {
            double total = 0;
            double highest = 0;
            int seen = 0;

            for (const auto &point : points)
            {
                if (point.contains(key) && point[key].is_number())
                {
                    double value = point[key].get<double>();

                    total += value;
                    highest = seen == 0 ? value : std::max(highest, value);
                    seen++;
                }
            }

            double value = how == Fold::Sum ? total : how == Fold::Max ? highest : (seen == 0 ? 0 : total / seen);
            result[key] = how == Fold::Average ? rounded(value) : std::round(value);
        }

        return result;
    }

    // The minutes of an hour that ended become one point of the hour, then minutes and hours too old are forgotten
    void sum_hour(Clock::time_point hour_start)
    {
        auto &database = ansekai::db::thread_connection();
        std::string from = timestamp(hour_start);
        std::string to = timestamp(hour_start + minute * 60);
        std::string resolution = std::to_string(minute.count());
        std::string hour = std::to_string(minute.count() * 60);

        if (database.query("SELECT 1 FROM metric_server WHERE resolution = $1 AND at = to_timestamp($2)", {hour, from}).empty())
        {
            std::vector<json> points;

            for (const auto &row : database.query("SELECT values::text FROM metric_server WHERE resolution = $1 AND at >= to_timestamp($2) AND at < to_timestamp($3)",
                                                  {resolution, from, to}))
            {
                points.push_back(json::parse(*row[0], nullptr, false));
            }

            if (!points.empty())
            {
                database.query("INSERT INTO metric_server (resolution, at, values) VALUES ($1, to_timestamp($2), $3::jsonb) ON CONFLICT DO NOTHING",
                               {hour, from, fold(points, kServerKeys).dump()});
            }
        }

        std::map<std::string, std::vector<json>> by_game;

        for (const auto &row : database.query("SELECT m.game_id::text, m.values::text FROM metric_games m WHERE m.resolution = $1 AND m.at >= to_timestamp($2) "
                                              "AND m.at < to_timestamp($3) AND NOT EXISTS (SELECT 1 FROM metric_games h WHERE h.game_id = m.game_id AND "
                                              "h.resolution = $4 AND h.at = to_timestamp($2))",
                                              {resolution, from, to, hour}))
        {
            by_game[*row[0]].push_back(json::parse(*row[1], nullptr, false));
        }

        for (const auto &[game_id, points] : by_game)
        {
            database.query("INSERT INTO metric_games (game_id, resolution, at, values) VALUES ($1::uuid, $2, to_timestamp($3), $4::jsonb) ON CONFLICT DO NOTHING",
                           {game_id, hour, from, fold(points, kGameKeys).dump()});
        }

        std::string minutes_until = timestamp(Clock::now() - minute * kMinutesKept);
        std::string hours_until = timestamp(Clock::now() - minute * 60 * kHoursKept);

        for (const char *table : {"metric_server", "metric_games"})
        {
            database.query(std::format("DELETE FROM {} WHERE resolution = $1 AND at < to_timestamp($2)", table), {resolution, minutes_until});
            database.query(std::format("DELETE FROM {} WHERE resolution = $1 AND at < to_timestamp($2)", table), {hour, hours_until});
        }
    }

    // How far back a graph goes and how close its points are
    struct Range
    {
        std::chrono::seconds resolution;
        std::chrono::seconds span;
    };

    std::optional<Range> range_of(const std::string &name)
    {
        auto hour = minute * 60;

        if (name == "1h")
        {
            return Range{minute, minute * 60};
        }

        if (name == "24h" || name.empty())
        {
            return Range{minute, minute * 60 * 24};
        }

        if (name == "7d")
        {
            return Range{hour, hour * 24 * 7};
        }

        if (name == "30d")
        {
            return Range{hour, hour * 24 * 30};
        }

        if (name == "90d")
        {
            return Range{hour, hour * 24 * 90};
        }

        return std::nullopt;
    }

    // The points of the server or of one game, in the order of their time
    json series(const Range &range, const std::string &game_id = "")
    {
        auto &database = ansekai::db::thread_connection();
        std::string since = timestamp(Clock::now() - range.span);
        std::string resolution = std::to_string(range.resolution.count());
        json points = json::array();

        auto rows = game_id.empty()
                        ? database.query("SELECT (extract(epoch FROM at) * 1000)::bigint, values::text FROM metric_server WHERE resolution = $1 AND "
                                         "at >= to_timestamp($2) ORDER BY at",
                                         {resolution, since})
                        : database.query("SELECT (extract(epoch FROM at) * 1000)::bigint, values::text FROM metric_games WHERE game_id = $3 AND "
                                         "resolution = $1 AND at >= to_timestamp($2) ORDER BY at",
                                         {resolution, since, ansekai::db::id(game_id)});

        for (const auto &row : rows)
        {
            json values = json::parse(*row[1], nullptr, false);

            values["at"] = std::stoll(*row[0]);
            points.push_back(std::move(values));
        }

        return {{"resolution", range.resolution.count()}, {"span", range.span.count()}, {"points", points}};
    }

    // The panel of this machine with its secret needs nothing, a Prometheus anywhere sends the token of the env file
    bool may_scrape(const Request &request)
    {
        if (ansekai::site::is_local(request))
        {
            return true;
        }

        std::string_view authorization = request.header("Authorization");

        return !token.empty() && authorization.starts_with("Bearer ") && ansekai::auth::same_text(authorization.substr(7), token);
    }

    Response prometheus(const Request &request)
    {
        if (!may_scrape(request))
        {
            return error_response(404, "not_found");
        }

        std::string text;
        auto line = [&text](std::string_view name, std::string_view type, std::string_view help)
        { text += std::format("# HELP {} {}\n# TYPE {} {}\n", name, help, name, type); };

        line("ansekai_requests_total", "counter", "Requests that got an answer, by the class of their status");
        text += std::format("ansekai_requests_total{{class=\"ok\"}} {}\n", requests.load() - server_errors.load() - client_errors.load());
        text += std::format("ansekai_requests_total{{class=\"4xx\"}} {}\n", client_errors.load());
        text += std::format("ansekai_requests_total{{class=\"5xx\"}} {}\n", server_errors.load());

        auto histogram = [&](std::string_view name, std::string_view help, const Histogram &values)
        {
            line(name, "histogram", help);
            auto counts = values.read();
            uint64_t seen = 0;

            for (std::size_t index = 0; index < kBuckets; index++)
            {
                seen += counts[index];
                text += std::format("{}_bucket{{le=\"{}\"}} {}\n", name, kBucketMs[index] / 1000.0, seen);
            }

            seen += counts[kBuckets];
            text += std::format("{}_bucket{{le=\"+Inf\"}} {}\n{}_sum {}\n{}_count {}\n", name, seen, name, static_cast<double>(values.micros.load()) / 1e6, name, seen);
        };

        histogram("ansekai_request_duration_seconds", "Time from reading a request to its answer", request_times);
        histogram("ansekai_tick_duration_seconds", "Time of a step of a room or a loop", tick_times);

        auto counter = [&](std::string_view name, std::string_view help, auto value)
        {
            line(name, "counter", help);
            text += std::format("{} {}\n", name, value);
        };

        auto gauge = [&](std::string_view name, std::string_view help, auto value)
        {
            line(name, "gauge", help);
            text += std::format("{} {}\n", name, value);
        };

        Process now = process();
        Live total;

        for (const auto &[game_id, game] : live_games())
        {
            total.rooms += game.rooms;
            total.room_players += game.room_players;
        }

        counter("ansekai_db_queries_total", "Queries of PostgreSQL", queries.load());
        counter("ansekai_db_query_failures_total", "Queries PostgreSQL refused", failed_queries.load());
        counter("ansekai_db_query_seconds_total", "Time the queries took", static_cast<double>(query_micros.load()) / 1e6);
        counter("ansekai_ticks_total", "Steps of rooms and loops", ticks.load());
        counter("ansekai_late_ticks_total", "Steps that took longer than the time they had", late_ticks.load());
        counter("ansekai_plugin_runs_total", "Runs of plugins", runs.load());
        counter("ansekai_plugin_failures_total", "Runs of plugins that crashed or ran out of time or memory", run_errors.load());
        counter("ansekai_room_sent_bytes_total", "Bytes the rooms here sent to their players, added every minute", room_sent.load());
        counter("ansekai_room_received_bytes_total", "Bytes the players sent to the rooms here, added every minute", room_received.load());
        gauge("ansekai_connections", "Live connections of game clients", ansekai::realtime::hub().open());
        gauge("ansekai_rooms", "Rooms open on this server", total.rooms);
        gauge("ansekai_room_players", "Players in the rooms of this server", total.room_players);
        gauge("ansekai_disk_used_ratio", "Share of the disk of the files in use", disk_used() / 100.0);
        counter("process_cpu_seconds_total", "CPU time of the server", now.cpu_seconds);
        gauge("process_resident_memory_bytes", "Memory of the server", now.memory);
        gauge("process_open_fds", "Open files and sockets", now.fds);
        gauge("ansekai_threads", "Threads of the server", now.threads);

        return {.content_type = "text/plain; version=0.0.4; charset=utf-8", .body = text};
    }

    // The graphs of the admin side: this server, or another member asked by the main
    Response admin_metrics(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto range = range_of(std::string(request.query_value("range")));

        if (!range)
        {
            return error_response(400, "invalid_range");
        }

        auto settings = ansekai::site::settings();
        std::string node = request.query_value("node");
        json nodes = json::array();

        for (const auto &row : ansekai::db::thread_connection().query("SELECT name FROM network_members ORDER BY role, joined_at, name"))
        {
            nodes.push_back(*row[0]);
        }

        if (nodes.empty())
        {
            nodes.push_back(settings->node_name);
        }

        if (node.empty() || node == settings->node_name)
        {
            return {.body = json{{"node", settings->node_name}, {"nodes", nodes}, {"series", series(*range)}}.dump()};
        }

        if (std::ranges::find(nodes, json(node)) == nodes.end())
        {
            return error_response(404, "node_not_found");
        }

        auto answer = ansekai::network::homes::call_member(node, "GET", "/api/network/metrics?range=" + std::string(request.query_value("range")), "", "",
                                                           ansekai::network::homes::ticket("-", "-", node, std::chrono::seconds(60)));

        if (!answer)
        {
            return answer.error();
        }

        json body = json::parse(answer->body, nullptr, false);

        if (answer->status != 200 || !body.is_object())
        {
            return error_response(502, "node_failed");
        }

        return {.body = json{{"node", node}, {"nodes", nodes}, {"series", body}}.dump()};
    }

    // The main asks a member for its own points
    Response member_metrics(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        auto range = range_of(std::string(request.query_value("range")));

        if (!ticket || ticket->user != "-" || ticket->game != "-" || !range)
        {
            return error_response(404, "not_found");
        }

        return {.body = series(*range).dump()};
    }

    // The graphs of a game for its owner, the main sends the request to the home of the game
    Response game_metrics(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string game_id = request.query_value("id");

        if (!is_uuid(game_id) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id))
        {
            return error_response(404, "game_not_found");
        }

        auto range = range_of(std::string(request.query_value("range")));

        if (!range)
        {
            return error_response(400, "invalid_range");
        }

        return {.body = series(*range, game_id).dump()};
    }
} // namespace

/**
 * A request that got its answer
 */
void ansekai::metrics::request(int status, std::chrono::microseconds took)
{
    requests++;
    server_errors += status >= 500 ? 1 : 0;
    client_errors += status >= 400 && status < 500 ? 1 : 0;
    request_times.add(took);
}

/**
 * A query of PostgreSQL
 */
void ansekai::metrics::query(std::chrono::microseconds took, bool failed)
{
    queries++;
    failed_queries += failed ? 1 : 0;
    query_micros += static_cast<uint64_t>(std::max<int64_t>(0, took.count()));
}

/**
 * A call of a game client
 */
void ansekai::metrics::game_call(const std::string &game_id, bool refused)
{
    count_game(game_id, [refused](GameCounts &counts)
    {
        counts.calls++;
        counts.refused += refused ? 1 : 0;
    });
}

/**
 * Something that went wrong for a game
 */
void ansekai::metrics::game_error(const std::string &game_id)
{
    count_game(game_id, [](GameCounts &counts) { counts.errors++; });
}

/**
 * A run of a plugin
 */
void ansekai::metrics::game_run(const std::string &game_id, bool failed)
{
    runs++;
    run_errors += failed ? 1 : 0;
    count_game(game_id, [failed](GameCounts &counts)
    {
        counts.runs++;
        counts.errors += failed ? 1 : 0;
    });
}

/**
 * A step of a room or a loop
 */
void ansekai::metrics::tick(const std::string &game_id, std::chrono::microseconds took, bool late, bool failed)
{
    ticks++;
    late_ticks += late ? 1 : 0;
    tick_times.add(took);
    count_game(game_id, [late, failed](GameCounts &counts)
    {
        counts.ticks++;
        counts.late_ticks += late ? 1 : 0;
        counts.errors += failed ? 1 : 0;
    });
}

/**
 * Steps of a room of this game on another server
 */
void ansekai::metrics::remote_ticks(const std::string &game_id, int64_t ticks_run, int64_t late, int64_t failed)
{
    count_game(game_id, [ticks_run, late, failed](GameCounts &counts)
    {
        counts.ticks += ticks_run;
        counts.late_ticks += late;
        counts.errors += failed;
    });
}

/**
 * Bytes of the players of a room of this game on another server
 */
void ansekai::metrics::remote_room_bytes(const std::string &game_id, int64_t sent, int64_t received)
{
    count_game(game_id, [sent, received](GameCounts &counts)
    {
        counts.room_sent += sent;
        counts.room_received += received;
    });
}

/**
 * Bytes of game clients
 */
void ansekai::metrics::game_bytes(const std::string &game_id, int64_t read, int64_t written)
{
    count_game(game_id, [read, written](GameCounts &counts)
    {
        counts.read += read;
        counts.written += written;
    });
}

/**
 * Read the settings
 */
void ansekai::metrics::configure(const core::Config &config)
{
    minute = std::chrono::seconds(config.metrics_minute_seconds);
    disk_folder = config.storage_path.empty() ? std::filesystem::path("storage") : std::filesystem::path(config.storage_path);
    token = config.metrics_token;
}

/**
 * Take a point every minute
 */
void ansekai::metrics::run(std::stop_token stop)
{
    std::mutex wait_mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(wait_mutex);
    Last last;
    auto hour = minute * 60;
    Clock::time_point summed{};

    while (true)
    {
        // Points sit on whole minutes, so the points of every member line up in a graph
        auto now = Clock::now();
        auto next = Clock::time_point(std::chrono::duration_cast<Clock::duration>((now.time_since_epoch() / minute + 1) * minute));

        if (wake.wait_until(lock, stop, next, [] { return false; }), stop.stop_requested())
        {
            return;
        }

        try
        {
            take(last, next - minute);

            auto hour_start = Clock::time_point(std::chrono::duration_cast<Clock::duration>(next.time_since_epoch() / hour * hour)) - hour;

            if (hour_start != summed)
            {
                summed = hour_start;
                sum_hour(hour_start);
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "metrics failed: " << error.what() << std::endl;
        }
    }
}

/**
 * Add the routes
 */
void ansekai::metrics::add_routes(Router &router)
{
    router.add("GET", "/metrics", prometheus);
    router.add("GET", "/api/admin/metrics", admin_metrics, RouteMode::Blocking);
    router.add("GET", "/api/network/metrics", member_metrics, RouteMode::Blocking);
    router.add("GET", "/api/game/metrics", game_metrics, RouteMode::Blocking);
}
