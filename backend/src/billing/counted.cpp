#include "ansekai/billing/counted.hpp"

#include "ansekai/billing/money.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/shared.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <iostream>
#include <set>

/**
 * Usings
 */
using ansekai::billing::counted::Rest;
using ansekai::billing::counted::Span;
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::usage::Use;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::chrono::seconds kMeasureEvery(60);
constexpr std::size_t kAccountsAtOnce = 100;

// Clocks of servers differ a little, and use waits some seconds in memory before its server tells it: a server counts from this long after payments started
constexpr std::chrono::seconds kMargin(60);

namespace
{
    std::chrono::seconds every = kMeasureEvery;
    std::chrono::seconds margin = kMargin;
    std::chrono::seconds late(1200); // The admins hear of a server that didn't tell its use this long

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    int64_t ms(std::chrono::seconds seconds)
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(seconds).count();
    }

    // This server in what is kept of all of them
    const std::string kHere;

    std::string clock_text(int64_t at)
    {
        return std::format("{:%Y-%m-%d %H:%M} UTC", std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::time_point(std::chrono::milliseconds(at))));
    }

    // Until when each server told everything it counted, as of the last time everybody was measured. A member that joined later than that had nothing before
    struct Servers
    {
        std::map<std::string, int64_t> until;
        std::map<std::string, int64_t> joined; // The members, without this one

        int64_t known(const std::string &server) const
        {
            auto told = until.find(server);
            auto member = joined.find(server);

            return std::max(told == until.end() ? 0 : told->second, member == joined.end() ? 0 : member->second);
        }
    };

    Servers servers_of(Database &database)
    {
        Servers servers;

        for (const auto &row : database.query("SELECT server, told_at FROM billing_servers"))
        {
            servers.until[*row[0]] = std::stoll(*row[1]);
        }

        for (const auto &row : database.query("SELECT name, (extract(epoch FROM joined_at) * 1000)::bigint FROM network_members WHERE name <> $1", {ansekai::site::settings()->node_name}))
        {
            servers.joined[*row[0]] = std::stoll(*row[1]);
        }

        return servers;
    }

    // Does what a server counted since this moment have a price
    bool has_price(const Span &span, const std::string &server, int64_t since)
    {
        return span.started && ansekai::billing::money::counts_since(*span.started, server == kHere ? 0 : ms(margin), since);
    }

    std::set<std::string> waiting_of(const Span &span, const Servers &servers)
    {
        std::set<std::string> waiting;

        for (const auto &[name, joined] : servers.joined)
        {
            if (!has_price(span, name, servers.known(name)))
            {
                waiting.insert(name);
            }
        }

        return waiting;
    }

    // The first moment of a month in milliseconds, nothing of it was used before
    int64_t month_start(Database &database, const std::string &month)
    {
        return std::stoll(*database.query("SELECT (extract(epoch FROM ($1 || '-01T00:00:00Z')::timestamptz) * 1000)::bigint", {month}).front()[0]);
    }

    // Did a server join again under its name since then, after the admin forgot it: it counts from nothing
    bool joined_since(const Servers &servers, const std::string &server, int64_t at)
    {
        auto joined = servers.joined.find(server);

        return joined != servers.joined.end() && joined->second > at;
    }

    // Keep what servers told of accounts, and count what is new of it when payments ran since the last time
    void note(Database &database, const Span &span, const std::vector<std::string> &accounts, const std::string &month, const ansekai::usage::Measured &measured, const Servers &servers)
    {
        std::map<std::string, std::map<std::string, ansekai::usage::Told>> seen;
        std::string list = "{";

        for (const std::string &account : accounts)
        {
            list += (list.size() > 1 ? "," : "") + account;
        }

        for (const auto &row : database.query("SELECT user_id, server, seen::text, seen_at FROM overage_use WHERE user_id = ANY($1::uuid[]) AND month = $2", {list + "}", month}))
        {
            seen[*row[0]][*row[1]] = {ansekai::usage::use_from(ansekai::core::stored_json(*row[2])), std::stoll(*row[3])};
        }

        int64_t start = month_start(database, month);

        for (const auto &[account, told] : measured.accounts)
        {
            const auto &known = seen[account];

            // Most accounts did nothing since the last time, only those that did are written
            auto is_new = [&](const auto &item)
            {
                auto old = known.find(item.first);

                return old == known.end() ? item.second.use.any() : item.second.use.above(joined_since(servers, item.first, old->second.at) ? Use{} : old->second.use).any();
            };

            if (std::ranges::none_of(told, is_new))
            {
                continue;
            }

            Transaction transaction(database);

            ansekai::db::line_up(database, "use:" + account);

            // Payments that end meanwhile wait for this one account
            if (database.query("SELECT 1 FROM billing_spans WHERE id = $1 AND ended_at IS NULL FOR SHARE", {std::to_string(span.id)}).empty())
            {
                return;
            }

            for (const auto &[server, one] : told)
            {
                auto rows = database.query("SELECT seen::text, seen_at, counted::text FROM overage_use WHERE user_id = $1 AND month = $2 AND server = $3", {account, month, server});
                int64_t seen_at = rows.empty() ? start : std::stoll(*rows.front()[1]);

                bool begins = rows.empty() || joined_since(servers, server, seen_at);
                Use before = begins ? Use{} : ansekai::usage::use_from(ansekai::core::stored_json(*rows.front()[0]));
                json counted = rows.empty() ? json::object() : ansekai::core::stored_json(*rows.front()[2]);
                Use more = one.use.above(before);

                if (!more.any() || (!rows.empty() && one.at <= seen_at))
                {
                    continue;
                }

                // A server that told everything since then had nothing new for this account until it did
                if (has_price(span, server, std::max(seen_at, servers.known(server))))
                {
                    Use priced = counted.is_object() && counted.contains(span.environment) ? ansekai::usage::use_from(counted[span.environment]) : Use{};

                    counted[span.environment] = ansekai::usage::use_json(priced + more);
                }

                database.query("INSERT INTO overage_use (user_id, month, server, seen, seen_at, counted) VALUES ($1, $2, $3, $4::jsonb, $5, $6::jsonb) "
                               "ON CONFLICT (user_id, month, server) DO UPDATE SET seen = EXCLUDED.seen, seen_at = EXCLUDED.seen_at, counted = EXCLUDED.counted",
                               {account, month, server, ansekai::usage::use_json(before.most(one.use)).dump(), std::to_string(one.at), counted.dump()});
            }

            transaction.commit();
        }
    }

    void keep_until(Database &database, const std::map<std::string, int64_t> &until)
    {
        database.query("INSERT INTO billing_servers (server, told_at) SELECT key, value::bigint FROM jsonb_each_text($1::jsonb) "
                       "ON CONFLICT (server) DO UPDATE SET told_at = GREATEST(billing_servers.told_at, EXCLUDED.told_at)",
                       {json(until).dump()});
    }

    // The admins hear of a server whose use isn't counted for long. One that is dead has a notice of its own
    void tell_late(const Span &span, const Servers &servers, const std::set<std::string> &waiting, int64_t now)
    {
        auto health = ansekai::network::gossip::health();

        for (const auto &[name, joined] : servers.joined)
        {
            auto member = health.find(name);
            bool alive = member != health.end() && member->second.status == "alive";

            if (!waiting.contains(name))
            {
                ansekai::site::alerts::clear("billing " + name);
            }
            else if (alive && now - std::max(*span.started, joined) > ms(late))
            {
                ansekai::site::alerts::raise("billing " + name, "The use of accounts on " + name + " isn't counted",
                                             "It didn't tell ScyllaDB what it counted since payments started at " + clock_text(*span.started) +
                                                 ". Nothing used there is charged or held back until it does, see its connection to ScyllaDB on the Network page.");
            }
        }
    }
} // namespace

/**
 * How often everybody is measured
 */
void ansekai::billing::counted::configure(std::chrono::seconds usage_every)
{
    every = std::min(usage_every, kMeasureEvery);
    margin = std::min(usage_every, kMargin);
    late = usage_every * 2;
}

/**
 * The payments that run
 */
std::optional<Span> ansekai::billing::counted::running(Database &database)
{
    auto rows = database.query("SELECT id, environment, started_at, (extract(epoch FROM created_at) * 1000)::bigint, COALESCE(measured_at, 0) FROM billing_spans WHERE ended_at IS NULL");

    if (rows.empty())
    {
        return std::nullopt;
    }

    const auto &row = rows.front();

    return Span{std::stoll(*row[0]), *row[1], row[2] ? std::optional<int64_t>(std::stoll(*row[2])) : std::nullopt, std::stoll(*row[3]), std::stoll(*row[4])};
}

/**
 * Follow a switch of payments
 */
void ansekai::billing::counted::follow(Database &database, const std::string &environment)
{
    auto same = [&environment](const std::optional<Span> &span) { return (span ? span->environment : "") == environment; };
    auto first = [&database] { return database.query("SELECT 1 FROM billing_spans LIMIT 1").empty(); };

    if (same(running(database)) && !first())
    {
        return;
    }

    std::optional<Span> ended;

    {
        Transaction transaction(database);

        ansekai::db::line_up(database, "billing spans");

        auto span = running(database);
        bool begins = first();

        if (same(span) && !begins)
        {
            return;
        }

        if (span)
        {
            database.query("UPDATE billing_spans SET ended_at = now() WHERE id = $1", {std::to_string(span->id)});
            ended = span;
        }

        // The first start of a build that keeps this: payments that run already go on, everything of the open months counts like it did until now.
        // While they are off the row only says that it was looked at
        if (begins)
        {
            database.query("INSERT INTO billing_spans (environment, started_at, ended_at) VALUES ($1, 0, CASE WHEN $1 = '' THEN now() END)", {environment});
        }
        else if (!environment.empty())
        {
            database.query("INSERT INTO billing_spans (environment) VALUES ($1)", {environment});
        }

        transaction.commit();
    }

    ansekai::site::alerts::clear("billing start");
    std::cerr << "payments " << (environment.empty() ? "are off, use has no price" : "run in the " + environment + " of Paddle") << std::endl;

    // What the other servers counted since they were heard last can't be told apart from what comes now, it stays free
    if (ended && ended->started && ansekai::scylla::enabled() && !servers_of(database).joined.empty() && now_ms() - ended->measured > ms(late))
    {
        ansekai::site::alerts::tell("Payments stopped while ScyllaDB was away",
                                    "What accounts used on the other servers since " + (ended->measured == 0 ? "payments started" : clock_text(ended->measured)) +
                                        " isn't charged: it can't be told apart from what they use now. Everything before that stays owed.");
    }
}

/**
 * Measure everybody
 */
bool ansekai::billing::counted::measure_all(Database &database)
{
    static std::chrono::steady_clock::time_point next;
    static int64_t last_span = 0;

    auto span = running(database);

    if (!span)
    {
        return false;
    }

    if (span->id == last_span && std::chrono::steady_clock::now() < next)
    {
        return false;
    }

    last_span = span->id;
    next = std::chrono::steady_clock::now() + every;

    int64_t began = now_ms();
    bool opens = !span->started;
    auto until = ansekai::usage::told_until();
    bool whole = until.has_value();

    // Nothing is counted or held back before every account was measured once: a part of the use from before would look like use of now
    auto not_yet = [&]
    {
        next = std::chrono::steady_clock::now() + std::min(every, std::chrono::seconds(10));

        if (began - span->created > ms(late))
        {
            ansekai::site::alerts::raise("billing start", "Payments run, but use isn't counted yet",
                                         "ScyllaDB didn't answer since they were turned on at " + clock_text(span->created) +
                                             ", so nobody knows what accounts used on the other servers before that. Nothing is charged or held back until it answers, what is used until then is free.");
        }

        return false;
    };

    if (opens && !whole)
    {
        return not_yet();
    }

    Servers servers = servers_of(database);
    auto waited = waiting_of(*span, servers);
    std::vector<std::string> months = open_months(database);
    std::vector<std::string> accounts;
    std::map<std::string, int64_t> told = until.value_or(std::map<std::string, int64_t>{});
    std::map<std::string, int64_t> newest; // Of members from before servers told until when

    // A server tells this month and the last one, the one before that doesn't change anymore
    if (!opens && months.size() > 2)
    {
        months.erase(months.begin(), months.end() - 2);
    }

    // Of deleted games too, their use stays on the bill
    for (const auto &row : database.query("SELECT DISTINCT owner_id FROM games"))
    {
        accounts.push_back(*row[0]);
    }

    for (std::size_t start = 0; start < accounts.size(); start += kAccountsAtOnce)
    {
        std::vector<std::string> some(accounts.begin() + static_cast<std::ptrdiff_t>(start), accounts.begin() + static_cast<std::ptrdiff_t>(std::min(accounts.size(), start + kAccountsAtOnce)));

        for (const std::string &month : months)
        {
            auto measured = ansekai::usage::measure(database, some, month);

            whole = whole && measured.whole;

            if (opens && !whole)
            {
                return not_yet();
            }

            for (const auto &[account, by_server] : measured.accounts)
            {
                for (const auto &[server, one] : by_server)
                {
                    newest[server] = std::max(newest[server], one.at);
                }
            }

            note(database, *span, some, month, measured, servers);
        }
    }

    if (opens)
    {
        if (database.query("UPDATE billing_spans SET started_at = $2, measured_at = $2 WHERE id = $1 AND ended_at IS NULL RETURNING 1", {std::to_string(span->id), std::to_string(began)}).empty())
        {
            return false;
        }

        span->started = began;
        ansekai::site::alerts::clear("billing start");
        std::cerr << "use has a price since " << clock_text(began) << std::endl;
    }
    else if (whole)
    {
        database.query("UPDATE billing_spans SET measured_at = $2 WHERE id = $1", {std::to_string(span->id), std::to_string(began)});
    }

    // Only a round that heard everybody says until when they told everything, this server's own part is always whole
    if (!whole)
    {
        told.clear();
    }
    else if (ansekai::usage::shared::any_before())
    {
        for (const auto &[name, joined] : servers.joined)
        {
            if (ansekai::usage::shared::from_before(name))
            {
                told[name] = newest.contains(name) ? std::min(newest[name], began) : began;
            }
        }
    }

    told[kHere] = began;
    keep_until(database, told);
    servers = servers_of(database);

    auto waiting = waiting_of(*span, servers);

    tell_late(*span, servers, waiting, began);

    return opens || waiting != waited;
}

/**
 * Measure one account
 */
void ansekai::billing::counted::measure_one(Database &database, const std::string &user_id)
{
    auto span = running(database);

    if (!span || !span->started)
    {
        return;
    }

    auto months = open_months(database);
    Servers servers = servers_of(database);

    for (std::size_t index = months.size() - std::min<std::size_t>(months.size(), 2); index < months.size(); index++)
    {
        note(database, *span, {user_id}, months[index], ansekai::usage::measure(database, {user_id}, months[index]), servers);
    }
}

/**
 * Use that has a price
 */
std::map<std::string, Use> ansekai::billing::counted::priced(Database &database, const std::string &user_id, const std::string &month, const std::string &environment)
{
    std::map<std::string, Use> servers;

    for (const auto &row : database.query("SELECT server, (counted -> $3)::text FROM overage_use WHERE user_id = $1 AND month = $2 AND counted ? $3", {user_id, month, environment}))
    {
        servers[*row[0]] = ansekai::usage::use_from(ansekai::core::stored_json(*row[1]));
    }

    return servers;
}

/**
 * Use that has none
 */
Rest ansekai::billing::counted::rest(Database &database, const Span &span, const std::string &user_id, const std::string &month)
{
    Rest rest;
    auto waiting = waiting_of(span, servers_of(database));

    for (const std::string &name : waiting)
    {
        rest.waiting[name] = {};
    }

    for (const auto &row : database.query("SELECT server, seen::text, (counted -> $3)::text FROM overage_use WHERE user_id = $1 AND month = $2", {user_id, month, span.environment}))
    {
        Use counted = row[2] ? ansekai::usage::use_from(ansekai::core::stored_json(*row[2])) : Use{};

        if (waiting.contains(*row[0]))
        {
            rest.waiting[*row[0]] = counted;
        }
        else
        {
            rest.free[*row[0]] = ansekai::usage::use_from(ansekai::core::stored_json(*row[1])).above(counted);
        }
    }

    return rest;
}

/**
 * The months that are still charged
 */
std::vector<std::string> ansekai::billing::counted::open_months(Database &database)
{
    std::vector<std::string> months;

    for (const auto &row : database.query("SELECT to_char(date_trunc('month', now() AT TIME ZONE 'UTC') - n * interval '1 month', 'YYYY-MM') FROM generate_series(0, 2) n ORDER BY n DESC"))
    {
        months.push_back(*row[0]);
    }

    return months;
}

void ansekai::billing::counted::forget_closed(Database &database)
{
    database.query("DELETE FROM overage_use WHERE month < $1", {open_months(database).front()});
}
