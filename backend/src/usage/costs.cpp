#include "ansekai/usage/costs.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/spend.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <future>
#include <optional>
#include <set>
#include <utility>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::usage::Traffic;
using ansekai::usage::Use;
using ansekai::usage::costs::GameUse;
using ansekai::usage::costs::Parts;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr double kGigabyte = 1000.0 * 1000.0 * 1000.0;
constexpr double kMegabyteMinute = 1000.0 * 1000.0 * 60.0; // In bytes for a second
constexpr double kMost = 1e18;                             // Of any number another server tells, more would only overflow the sums
constexpr int kMonths = 13;                                // The one that runs and the twelve before it
constexpr int kDaysAtOnce = 5000;
constexpr std::chrono::seconds kTicket(60);
constexpr ansekai::limits::Rule kLooks{ansekai::limits::Scope::AnyIp, 60, 60, 0}; // Each asks every region the account has games in

namespace
{
    ansekai::limits::Limiter limiter;

    // The columns of usage_days in the order of the numbers below
    #define ANSEKAI_DAY_COLUMNS "read_bytes, write_bytes, download_bytes, runs, plugin_cpu_micros, plugin_byte_seconds, loop_ticks, loop_cpu_micros, loop_byte_seconds, " \
                                "room_ticks, room_cpu_micros, room_byte_seconds, mails"

    constexpr std::size_t kNumbers = 13;
    constexpr std::size_t kNumbersBefore = 12; // Of a server that knows no mails yet

    std::array<int64_t, kNumbers> numbers_of(const Traffic &traffic)
    {
        return {traffic.read, traffic.write, traffic.file_downloads, traffic.runs, traffic.cpu_micros, traffic.run_byte_seconds,
                traffic.ticks - traffic.room_ticks, traffic.tick_cpu_micros - traffic.room_cpu_micros, traffic.loop_byte_seconds - traffic.room_byte_seconds,
                traffic.room_ticks, traffic.room_cpu_micros, traffic.room_byte_seconds, traffic.mails};
    }

    Parts parts_of(const std::array<double, kNumbers> &at)
    {
        return {.use = {.read = at[0], .write = at[1], .downloads = at[2], .runs = at[3], .plugin_cpu_micros = at[4], .plugin_byte_seconds = at[5], .ticks = at[6], .loop_cpu_micros = at[7],
                        .loop_byte_seconds = at[8], .mails = at[12]},
                .room_ticks = at[9],
                .room_cpu_micros = at[10],
                .room_byte_seconds = at[11]};
    }

    std::array<double, kNumbers> numbers_of(const Parts &parts)
    {
        const Use &use = parts.use;

        return {use.read, use.write, use.downloads, use.runs, use.plugin_cpu_micros, use.plugin_byte_seconds, use.ticks, use.loop_cpu_micros, use.loop_byte_seconds, parts.room_ticks,
                parts.room_cpu_micros, parts.room_byte_seconds, use.mails};
    }

    // What of the month no day is known of: it was used before days were counted
    Parts undated(const GameUse &game)
    {
        Parts known;

        for (const auto &[day, parts] : game.days)
        {
            known = known + parts;
        }

        Use dated = known.use;

        dated.ticks += known.room_ticks;
        dated.loop_cpu_micros += known.room_cpu_micros;
        dated.loop_byte_seconds += known.room_byte_seconds;

        Parts left{.use = game.month.above(dated)};

        left.mixed_ticks = std::exchange(left.use.ticks, 0);
        left.mixed_cpu_micros = std::exchange(left.use.loop_cpu_micros, 0);
        left.mixed_byte_seconds = std::exchange(left.use.loop_byte_seconds, 0);

        return left;
    }

    // Loops and rooms pay for the same three things, plugins for runs in place of ticks
    json code_json(const char *count, double counted, double count_dollars, double cpu_micros, double byte_seconds)
    {
        double cpu = cpu_micros / 1e6;
        double memory = byte_seconds / kMegabyteMinute;

        return {{count, counted},
                {"countDollars", count_dollars},
                {"cpuSeconds", cpu},
                {"cpuDollars", cpu * ansekai::usage::kDollarsPerCpuSecond},
                {"megabyteMinutes", memory},
                {"memoryDollars", memory * ansekai::usage::kDollarsPerMegabyteMinute},
                {"dollars", count_dollars + cpu * ansekai::usage::kDollarsPerCpuSecond + memory * ansekai::usage::kDollarsPerMegabyteMinute}};
    }

    double dollars_in(const json &services, const char *name)
    {
        auto service = services.find(name);

        return service == services.end() ? 0 : (*service)["dollars"].get<double>();
    }

    double all_dollars(const json &services)
    {
        double sum = 0;

        for (const auto &[name, service] : services.items())
        {
            sum += service["dollars"].get<double>();
        }

        return sum;
    }

    double fine(double dollars)
    {
        return std::round(dollars * 1e6) / 1e6;
    }

    // A month like 2026-12, nothing for anything else
    std::optional<std::chrono::year_month> month_of(const std::string &text)
    {
        bool digits = text.size() == 7 && text[4] == '-' && std::ranges::all_of(text.substr(0, 4) + text.substr(5), [](char sign) { return sign >= '0' && sign <= '9'; });
        int month = digits ? std::stoi(text.substr(5)) : 0;

        return month >= 1 && month <= 12 ? std::optional(std::chrono::year(std::stoi(text.substr(0, 4))) / month) : std::nullopt;
    }

    // What the account used on the other servers its games live on, all asked at once. The names of the regions that didn't answer come back
    std::set<std::string> ask_homes(const std::string &user, const std::string &month, const std::map<std::string, std::string> &homes, const std::map<std::string, std::string> &home_of_game,
                                    std::map<std::string, GameUse> &games)
    {
        std::set<std::string> silent;
        std::vector<std::pair<std::string, std::future<std::optional<json>>>> asked;

        for (const auto &[home, region] : homes)
        {
            // Gossip knows already, nobody waits for it
            if (ansekai::network::homes::down(home))
            {
                silent.insert(region);
                continue;
            }

            asked.emplace_back(home, std::async(std::launch::async, [home, month, ticket = ansekai::network::homes::member_ticket("costs", user, "-", home, kTicket)]() -> std::optional<json>
            {
                auto answer = ansekai::network::homes::call_member(home, "GET", "/api/network/costs?month=" + month, "", "", ticket);

                return answer && answer->status == 200 ? std::optional(ansekai::core::parse_json(answer->body)) : std::nullopt;
            }));
        }

        for (auto &[home, answer] : asked)
        {
            std::optional<json> body;

            try
            {
                body = answer.get();
            }
            catch (const std::exception &)
            {
                // No answer is no answer, whatever the reason was
            }

            if (!body)
            {
                silent.insert(homes.at(home));
                continue;
            }

            // A server only speaks for the games that live on it
            for (auto &[id, use] : ansekai::usage::costs::use_from(*body))
            {
                auto place = home_of_game.find(id);

                if (place == home_of_game.end() || place->second != home)
                {
                    continue;
                }

                // Beside what this server counted for it, like the bill has it
                GameUse &game = games[id];

                game.month = game.month + use.month;

                for (const auto &[day, parts] : use.days)
                {
                    game.days[day] = game.days[day] + parts;
                }
            }
        }

        return silent;
    }

    Response show_costs(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (auto verdict = limiter.check("costs " + user->id, {.rules = {kLooks}, .allow = {}, .block = {}}, ""); verdict.status != 0)
        {
            return {.status = 429, .body = json{{"error", "too_many_requests"}, {"retryAfter", verdict.retry_after}}.dump()};
        }

        auto &database = ansekai::db::thread_connection();
        auto now = std::chrono::system_clock::now();
        std::chrono::year_month_day today = std::chrono::floor<std::chrono::days>(now);
        std::string running = std::format("{:%Y-%m}", today.year() / today.month());
        std::string wanted = request.query_value("month");
        json months = json::array();

        // Every month since the account is there, as far back as days are kept
        for (const auto &row : database.query("SELECT to_char(m, 'YYYY-MM') FROM users u CROSS JOIN LATERAL generate_series(greatest(date_trunc('month', u.created_at AT TIME ZONE 'UTC'), "
                                              "date_trunc('month', now() AT TIME ZONE 'UTC') - $2::int * interval '1 month'), date_trunc('month', now() AT TIME ZONE 'UTC'), interval '1 month') m "
                                              "WHERE u.id = $1 ORDER BY 1 DESC",
                                              {user->id, std::to_string(kMonths - 1)}))
        {
            months.push_back(*row[0]);
        }

        wanted = wanted.empty() ? running : wanted;

        auto month = month_of(wanted);

        if (!month || (wanted != running && !std::ranges::contains(months, json(wanted))))
        {
            return error_response(400, "invalid_month");
        }

        auto plan = ansekai::auth::find_plan(user->plan);
        auto self = ansekai::site::settings()->node_name;
        std::map<std::string, GameUse> games = ansekai::usage::costs::use_of(database, user->id, wanted);
        std::map<std::string, std::string> homes; // The servers to ask and their regions
        std::map<std::string, std::string> home_of_game;
        auto rows = database.query("SELECT g.id, g.name, g.home, COALESCE(m.region, g.region), g.deleted_at IS NOT NULL, "
                                   "g.deleted_at IS NULL OR g.deleted_at >= to_date($2 || '-01', 'YYYY-MM-DD') FROM games g LEFT JOIN network_members m ON m.name = g.home "
                                   "WHERE g.owner_id = $1 AND g.created_at < to_date($2 || '-01', 'YYYY-MM-DD') + interval '1 month 1 day' ORDER BY g.created_at",
                                   {user->id, wanted});

        for (const auto &row : rows)
        {
            home_of_game[*row[0]] = *row[2];

            // One that was gone before the month began used nothing in it
            if (*row[5] == "t" && !row[2]->empty() && *row[2] != self)
            {
                homes[*row[2]] = *row[3];
            }
        }

        std::set<std::string> silent = ask_homes(user->id, wanted, homes, home_of_game, games);

        // The plan of that month like the bill takes it, the account may have another one by now
        auto had = ansekai::auth::find_plan(ansekai::billing::plan_of_month(database, user->id, wanted, user->plan));
        double included = had ? static_cast<double>(had->included_runs) : 0;
        auto runs = ansekai::usage::costs::paid_runs(games, included);
        json list = json::array();
        double total = 0;

        for (const auto &row : rows)
        {
            const GameUse &use = games[*row[0]];
            Parts before = undated(use);
            Parts whole = before;
            json days = json::array();
            double paid = runs[*row[0]][0];
            double dated = 0;

            for (const auto &[day, parts] : use.days)
            {
                json services = ansekai::usage::costs::services_json(parts, runs[*row[0]][day]);

                days.push_back({day, fine(dollars_in(services, "rooms")), fine(dollars_in(services, "plugins")), fine(dollars_in(services, "realtime")), fine(dollars_in(services, "files")),
                                fine(dollars_in(services, "loops")), fine(dollars_in(services, "mails"))});
                dated += all_dollars(services);
                paid += runs[*row[0]][day];
                whole = whole + parts;
            }

            // A deleted game that cost nothing has nothing to say here
            if (*row[4] == "t" && !whole.any())
            {
                continue;
            }

            json services = ansekai::usage::costs::services_json(whole, paid);
            double dollars = all_dollars(services);

            total += dollars;
            list.push_back({{"id", *row[0]}, {"name", *row[1]}, {"region", *row[3]}, {"deleted", *row[4] == "t"}, {"dollars", fine(dollars)}, {"undatedDollars", fine(std::max(dollars - dated, 0.0))},
                            {"services", services}, {"days", days}});
        }

        json body = {{"month", wanted}, {"months", months}, {"days", static_cast<unsigned>((*month / std::chrono::last).day())}, {"today", nullptr}, {"dollars", fine(total)},
                     {"estimatedDollars", nullptr}, {"free", false}, {"plan", nullptr}, {"games", list}, {"silent", silent}};

        // The month that runs: how it goes on, and what is left of the plan
        if (wanted == running)
        {
            double elapsed = std::chrono::duration<double, std::ratio<86400>>(now - std::chrono::sys_days(*month / 1)).count();
            double days = body["days"].get<double>();

            body["today"] = static_cast<unsigned>(today.day());
            body["estimatedDollars"] = fine(total * (1 + (days - elapsed) / std::max(elapsed, 1.0))); // The first day counts whole, a busy first hour says little

            // While payments are off nothing is charged, neither now nor later. What was used until they came on is in neither number of the plan
            body["free"] = !ansekai::billing::enabled();

            if (!body["free"].get<bool>())
            {
                auto standing = ansekai::usage::standing_of(database, user->id);

                // Billing writes the credit of a new account a moment after it is made, until then its plan says it
                int64_t credit = standing.credit > 0 ? standing.credit - standing.free : plan ? plan->included_cents : 0;

                body["plan"] = {{"creditDollars", static_cast<double>(credit) / 100},
                                {"usedDollars", static_cast<double>(std::max<int64_t>(standing.used - standing.free, 0)) / 100},
                                {"freeDollars", static_cast<double>(standing.free) / 100}};
            }
        }

        return {.body = body.dump()};
    }

    // The main asks what the games of an account used here
    Response member_costs(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_member_ticket(request, "costs");
        std::string month = request.query_value("month");

        if (!ticket || !ansekai::core::is_uuid(ticket->user) || !month_of(month))
        {
            return error_response(404, "not_found");
        }

        return {.body = ansekai::usage::costs::use_json(ansekai::usage::costs::use_of(ansekai::db::thread_connection(), ticket->user, month)).dump()};
    }
} // namespace

Parts Parts::operator+(const Parts &other) const
{
    return {.use = use + other.use,
            .room_ticks = room_ticks + other.room_ticks,
            .room_cpu_micros = room_cpu_micros + other.room_cpu_micros,
            .room_byte_seconds = room_byte_seconds + other.room_byte_seconds,
            .mixed_ticks = mixed_ticks + other.mixed_ticks,
            .mixed_cpu_micros = mixed_cpu_micros + other.mixed_cpu_micros,
            .mixed_byte_seconds = mixed_byte_seconds + other.mixed_byte_seconds};
}

bool Parts::any() const
{
    return use.any() || room_ticks > 0 || room_cpu_micros > 0 || room_byte_seconds > 0 || mixed_ticks > 0 || mixed_cpu_micros > 0 || mixed_byte_seconds > 0;
}

/**
 * Add what a game used to its day
 */
void ansekai::usage::costs::add_day(Database &database, const std::string &game_id, const Traffic &traffic)
{
    auto numbers = numbers_of(traffic);

    // A game that only uploaded or failed costs nothing and gets no row
    if (std::ranges::all_of(numbers, [](int64_t number) { return number == 0; }))
    {
        return;
    }

    std::vector<ansekai::db::Value> values = {game_id};

    for (int64_t number : numbers)
    {
        values.push_back(std::to_string(number));
    }

    database.query("INSERT INTO usage_days AS d (game_id, day, " ANSEKAI_DAY_COLUMNS ") SELECT id, (now() AT TIME ZONE 'UTC')::date, $2::bigint, $3::bigint, $4::bigint, $5::bigint, $6::bigint, "
                   "$7::bigint, $8::bigint, $9::bigint, $10::bigint, $11::bigint, $12::bigint, $13::bigint, $14::bigint FROM games WHERE id = $1 ON CONFLICT (game_id, day) DO UPDATE SET "
                   "read_bytes = d.read_bytes + EXCLUDED.read_bytes, write_bytes = d.write_bytes + EXCLUDED.write_bytes, download_bytes = d.download_bytes + EXCLUDED.download_bytes, "
                   "runs = d.runs + EXCLUDED.runs, plugin_cpu_micros = d.plugin_cpu_micros + EXCLUDED.plugin_cpu_micros, "
                   "plugin_byte_seconds = d.plugin_byte_seconds + EXCLUDED.plugin_byte_seconds, loop_ticks = d.loop_ticks + EXCLUDED.loop_ticks, "
                   "loop_cpu_micros = d.loop_cpu_micros + EXCLUDED.loop_cpu_micros, loop_byte_seconds = d.loop_byte_seconds + EXCLUDED.loop_byte_seconds, "
                   "room_ticks = d.room_ticks + EXCLUDED.room_ticks, room_cpu_micros = d.room_cpu_micros + EXCLUDED.room_cpu_micros, "
                   "room_byte_seconds = d.room_byte_seconds + EXCLUDED.room_byte_seconds, mails = d.mails + EXCLUDED.mails",
                   values);
}

/**
 * What the games of an account used on this server
 */
std::map<std::string, GameUse> ansekai::usage::costs::use_of(Database &database, const std::string &account, const std::string &month)
{
    std::map<std::string, GameUse> games;

    // Nothing moves from the meter to the database between the two, or a number would stand in the month and on no day
    auto held = ansekai::usage::meter().hold_flush();
    auto clock = database.query("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM'), EXTRACT(DAY FROM now() AT TIME ZONE 'UTC')::int").front();

    for (auto &[id, use] : ansekai::usage::use_by_game(database, account, month))
    {
        if (use.any())
        {
            games[id].month = use;

            // What waits in the meter belongs to today
            if (Parts waits = *clock[0] == month ? parts_of([&] { std::array<double, kNumbers> at{}; std::ranges::copy(numbers_of(ansekai::usage::meter().pending(id)), at.begin()); return at; }()) : Parts{}; waits.any())
            {
                games[id].days[std::stoi(*clock[1])] = waits;
            }
        }
    }

    for (const auto &row : database.query("SELECT d.game_id, EXTRACT(DAY FROM d.day)::int, " ANSEKAI_DAY_COLUMNS " FROM usage_days d JOIN games g ON g.id = d.game_id WHERE g.owner_id = $1 "
                                          "AND d.day >= to_date($2 || '-01', 'YYYY-MM-DD') AND d.day < to_date($2 || '-01', 'YYYY-MM-DD') + interval '1 month'",
                                          {account, month}))
    {
        std::array<double, kNumbers> at{};

        for (std::size_t index = 0; index < at.size(); index++)
        {
            at[index] = static_cast<double>(std::stoll(*row[index + 2]));
        }

        Parts &day = games[*row[0]].days[std::stoi(*row[1])];

        day = day + parts_of(at);
    }

    return games;
}

/**
 * Use as the servers tell it
 */
json ansekai::usage::costs::use_json(const std::map<std::string, GameUse> &games)
{
    json list = json::object();

    for (const auto &[id, game] : games)
    {
        json days = json::object();

        for (const auto &[day, parts] : game.days)
        {
            days[std::to_string(day)] = numbers_of(parts);
        }

        list[id] = {{"month", ansekai::usage::use_json(game.month)}, {"days", days}};
    }

    return {{"games", list}};
}

std::map<std::string, GameUse> ansekai::usage::costs::use_from(const json &body)
{
    std::map<std::string, GameUse> games;
    auto safe = [](double number) { return std::isfinite(number) ? std::clamp(number, 0.0, kMost) : 0.0; };

    if (!body.is_object() || !body.contains("games") || !body["games"].is_object())
    {
        return games;
    }

    for (const auto &[id, told] : body["games"].items())
    {
        if (!ansekai::core::is_uuid(id) || !told.is_object())
        {
            continue;
        }

        GameUse &game = games[id];
        json month = told.contains("month") && told["month"].is_object() ? told["month"] : json::object();

        game.month = ansekai::usage::use_from(month).with({}, [&safe](double number, double) { return safe(number); });

        for (const auto &[name, numbers] : (told.contains("days") && told["days"].is_object() ? told["days"] : json::object()).items())
        {
            int day = name.size() <= 2 && std::ranges::all_of(name, [](char sign) { return sign >= '0' && sign <= '9'; }) && !name.empty() ? std::stoi(name) : 0;
            std::array<double, kNumbers> at{};

            if (day < 1 || day > 31 || !numbers.is_array() || numbers.size() < kNumbersBefore || !std::ranges::all_of(numbers, [](const json &number) { return number.is_number(); }))
            {
                continue;
            }

            for (std::size_t index = 0; index < std::min(at.size(), numbers.size()); index++)
            {
                at[index] = safe(numbers[index].get<double>());
            }

            game.days[day] = parts_of(at);
        }
    }

    return games;
}

/**
 * What the services cost
 */
json ansekai::usage::costs::services_json(const Parts &parts, double paid_runs)
{
    const Use &use = parts.use;
    double read = use.read / kGigabyte * kReadDollarsPerGb;
    double written = use.write / kGigabyte * kWriteDollarsPerGb;
    json services = json::object();
    auto ticks = [](double count) { return count / 1e6 * kDollarsPerMillionTicks; };

    if (parts.room_ticks > 0 || parts.room_cpu_micros > 0 || parts.room_byte_seconds > 0)
    {
        services["rooms"] = code_json("ticks", parts.room_ticks, ticks(parts.room_ticks), parts.room_cpu_micros, parts.room_byte_seconds);
    }

    if (use.runs > 0 || use.plugin_cpu_micros > 0 || use.plugin_byte_seconds > 0)
    {
        services["plugins"] = code_json("runs", use.runs, paid_runs / 1e6 * kDollarsPerMillionRuns, use.plugin_cpu_micros, use.plugin_byte_seconds);
        services["plugins"]["paidRuns"] = paid_runs;
    }

    if (use.read > 0 || use.write > 0)
    {
        services["realtime"] = {{"readBytes", use.read}, {"readDollars", read}, {"writeBytes", use.write}, {"writeDollars", written}, {"dollars", read + written}};
    }

    if (use.downloads > 0)
    {
        services["files"] = {{"downloadBytes", use.downloads}, {"dollars", use.downloads / kGigabyte * kFileDownloadDollarsPerGb}};
    }

    if (use.mails > 0)
    {
        services["mails"] = {{"count", use.mails}, {"dollars", use.mails / 1e3 * kDollarsPerThousandMails}};
    }

    if (use.ticks > 0 || use.loop_cpu_micros > 0 || use.loop_byte_seconds > 0)
    {
        services["loops"] = code_json("ticks", use.ticks, ticks(use.ticks), use.loop_cpu_micros, use.loop_byte_seconds);
    }

    if (parts.mixed_ticks > 0 || parts.mixed_cpu_micros > 0 || parts.mixed_byte_seconds > 0)
    {
        services["mixed"] = code_json("ticks", parts.mixed_ticks, ticks(parts.mixed_ticks), parts.mixed_cpu_micros, parts.mixed_byte_seconds);
    }

    return services;
}

/**
 * The runs a plan doesn't pay
 */
std::map<std::string, std::map<int, double>> ansekai::usage::costs::paid_runs(const std::map<std::string, GameUse> &games, double included)
{
    std::map<int, std::map<std::string, double>> by_day;
    std::map<std::string, std::map<int, double>> paid;
    double so_far = 0;

    for (const auto &[id, game] : games)
    {
        by_day[0][id] = undated(game).use.runs;

        for (const auto &[day, parts] : game.days)
        {
            by_day[day][id] = parts.use.runs;
        }
    }

    for (const auto &[day, runs] : by_day)
    {
        double all = 0;

        for (const auto &[id, count] : runs)
        {
            all += count;
        }

        double above = std::max(so_far + all - included, 0.0) - std::max(so_far - included, 0.0);

        for (const auto &[id, count] : runs)
        {
            paid[id][day] = all > 0 ? above * count / all : 0;
        }

        so_far += all;
    }

    return paid;
}

/**
 * Delete old days
 */
void ansekai::usage::costs::sweep(Database &database)
{
    while (database.query("DELETE FROM usage_days WHERE ctid = ANY(ARRAY(SELECT ctid FROM usage_days WHERE day < date_trunc('month', now() AT TIME ZONE 'UTC') - $1::int * interval '1 month' LIMIT $2::int)) "
                          "RETURNING 1",
                          {std::to_string(kMonths - 1), std::to_string(kDaysAtOnce)})
               .size() == static_cast<std::size_t>(kDaysAtOnce))
    {
    }
}

/**
 * Add the routes
 */
void ansekai::usage::costs::add_routes(Router &router)
{
    router.add("GET", "/api/costs", [](const Request &request) { return show_costs(request); }, RouteMode::Blocking);
    router.add("GET", "/api/network/costs", [](const Request &request) { return member_costs(request); }, RouteMode::Blocking);
}
