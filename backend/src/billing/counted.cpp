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
#include <exception>
#include <format>
#include <iostream>
#include <mutex>
#include <set>
#include <utility>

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
        std::set<std::string> again;           // Names that had a server before the one of now

        int64_t known(const std::string &server) const
        {
            auto told = until.find(server);
            auto member = joined.find(server);

            return std::max(told == until.end() ? 0 : told->second, member == joined.end() ? 0 : member->second);
        }

        // The same for the membership before the one of now, 0 when only the one of now told something
        int64_t told_before(const std::string &server) const
        {
            auto told = until.find(server);
            auto member = joined.find(server);

            return told == until.end() || (member != joined.end() && told->second > member->second) ? 0 : told->second;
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

        for (const auto &row : database.query("SELECT name FROM network_forgotten UNION SELECT name FROM network_removed"))
        {
            servers.again.insert(*row[0]);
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

    // What is kept of a server for an account in a month
    struct Kept
    {
        Use seen;
        int64_t seen_at = 0;
        json counted = json::object();
        std::optional<int64_t> joined; // When the membership began that the numbers are of, 0 for one that is over and for this server. Empty in rows 1.19.0 wrote
    };

    std::optional<Kept> kept_of(Database &database, const std::string &account, const std::string &month, const std::string &server)
    {
        auto rows = database.query("SELECT seen::text, seen_at, counted::text, CASE WHEN joined_for = seen_at THEN joined END FROM overage_use WHERE user_id = $1 AND month = $2 AND server = $3", {account, month, server});

        if (rows.empty())
        {
            return std::nullopt;
        }

        const auto &row = rows.front();
        Kept kept{ansekai::usage::use_from(ansekai::core::stored_json(*row[0])), std::stoll(*row[1]), ansekai::core::stored_json(*row[2]),
                  row[3] ? std::optional<int64_t>(std::stoll(*row[3])) : std::nullopt};

        if (!kept.counted.is_object())
        {
            kept.counted = json::object();
        }

        return kept;
    }

    // The membership that numbers of this moment are of when nothing but the time tells, 0 for one that is over
    int64_t membership_at(const Servers &servers, const std::string &server, int64_t at)
    {
        auto joined = servers.joined.find(server);

        return joined == servers.joined.end() || (at < joined->second && servers.again.contains(server)) ? 0 : joined->second;
    }

    // The membership the numbers of a server are of, 0 when it is over: only a rest of them may be new then
    int64_t membership_of(const Servers &servers, const std::string &server, const ansekai::usage::Told &told)
    {
        switch (told.life)
        {
        case ansekai::usage::Life::Present:
            return told.joined;
        case ansekai::usage::Life::Ended:
            return 0;
        case ansekai::usage::Life::Unknown:
            break;
        }

        return membership_at(servers, server, told.at);
    }

    int64_t membership_of(const Servers &servers, const std::string &server, const Kept &kept)
    {
        return kept.joined.value_or(membership_at(servers, server, kept.seen_at));
    }

    // What an account used on a server on top of what is kept
    struct Step
    {
        Use more;
        bool begins = false; // The first numbers of a membership: it counts from nothing, whatever is kept of the one before
        bool late = false;   // Older than what is kept, or than the server that signs nothing yet: it says nothing
    };

    Step step_of(const Servers &servers, const std::string &server, const std::optional<Kept> &kept, const ansekai::usage::Told &told)
    {
        int64_t membership = membership_of(servers, server, told);
        bool begins = kept && membership != 0 && membership != membership_of(servers, server, *kept);

        // A server the admin forgot may still run and write under its name: once the one of now was counted that says nothing anymore, and neither does a row
        // that nobody signed from before it
        auto present = servers.joined.find(server);
        bool over = membership == 0 && present != servers.joined.end();
        bool stale = over && (told.life == ansekai::usage::Life::Unknown || (kept && membership_of(servers, server, *kept) == present->second));

        return {told.use.above(kept && !begins ? kept->seen : Use{}), begins, stale || (kept && !begins && told.at <= kept->seen_at)};
    }

    // 1.19.0 counted the use of some servers twice, what the numbers show for sure is taken back, once for every row:
    // - One that went back to 1.18.0 has a signed row that stands still and an unsigned one that goes on. Their sum was taken for what it used, so what was seen
    //   is more than either says and no more than both together. The signed one is what came twice, however far the server is by now
    // - One that joined again under its name can't have more counted than was seen of it while nothing of the new membership was
    // A server that only tells less than before may be back from a backup, and one that is on a build of now again can't be told from that. Those are left alone:
    // what was seen of them stays, and nothing counts until they are past it
    bool mend(Database &database, const Servers &servers, const std::string &server, const std::string &month, Kept &kept, const ansekai::usage::Told &told)
    {
        auto joined = servers.joined.find(server);
        bool mended = false;

        if (joined == servers.joined.end())
        {
            return false;
        }

        if (told.frozen && kept.seen_at >= joined->second && kept.seen.above(told.use).any() && !kept.seen.above(told.use + *told.frozen).any())
        {
            auto less = [](double first, double second) { return std::min(first, second); };

            kept.seen = kept.seen.above(*told.frozen);

            for (auto &[environment, use] : kept.counted.items())
            {
                use = ansekai::usage::use_json(ansekai::usage::use_from(use).with(kept.seen, less));
            }

            mended = true;
        }

        // The numbers of the membership before are still the last ones, and it was the only one this month
        if (joined->second > kept.seen_at && database
                                                     .query("SELECT 1 FROM network_forgotten WHERE name = $1 AND forgotten_at >= to_timestamp($2::bigint / 1000.0) LIMIT 2",
                                                            {server, std::to_string(month_start(database, month))})
                                                     .size() == 1)
        {
            for (auto &[environment, use] : kept.counted.items())
            {
                Use counted = ansekai::usage::use_from(use);

                if (counted.above(kept.seen).any())
                {
                    use = ansekai::usage::use_json(counted.above(kept.seen));
                    mended = true;
                }
            }
        }

        if (mended)
        {
            std::cerr << "use on " << server << " in " << month << " was counted twice by the release before, it is taken back" << std::endl;
        }

        return mended;
    }

    // Accounts whose limits have to follow, until that is done: what the servers count and what has a price went apart or came together. And those where the
    // two stay apart, the runs that a plan includes make their distance another one with every run, or where ScyllaDB didn't say whether they do
    std::mutex moved_mutex;

    // The servers that have a row of an account in a month everybody reads, empty when ScyllaDB didn't answer
    std::optional<std::set<std::string>> rows_of(const std::string &user_id, const std::string &month)
    {
        auto heard = ansekai::usage::shared::heard({user_id}, month);

        if (!heard)
        {
            return std::nullopt;
        }

        std::set<std::string> servers;

        for (const auto &[name, row] : (*heard)[user_id])
        {
            servers.insert(name);
        }

        return servers;
    }

    // The answer to that for the transaction that comes next on this thread, and whether the last one missed it
    struct Rows
    {
        std::string user = {};
        std::string month = {};
        bool missing = false;
        bool asked = false;
        std::optional<std::set<std::string>> servers = {}; // Empty when it was asked and didn't answer
    };

    thread_local Rows t_rows;

    std::set<std::string> moved;
    std::set<std::string> apart;

    // Keep what servers told of accounts, and count what is new of it when payments ran since the last time
    void note(Database &database, const Span &span, const std::vector<std::string> &accounts, const std::string &month, const ansekai::usage::Measured &measured, const Servers &servers)
    {
        std::map<std::string, std::map<std::string, Kept>> known;
        std::string list = "{";

        for (const std::string &account : accounts)
        {
            list += (list.size() > 1 ? "," : "") + account;
        }

        for (const auto &row : database.query("SELECT user_id, server, seen::text, seen_at, CASE WHEN joined_for = seen_at THEN joined END FROM overage_use WHERE user_id = ANY($1::uuid[]) AND month = $2", {list + "}", month}))
        {
            known[*row[0]][*row[1]] = {ansekai::usage::use_from(ansekai::core::stored_json(*row[2])), std::stoll(*row[3]), json::object(),
                                       row[4] ? std::optional<int64_t>(std::stoll(*row[4])) : std::nullopt};
        }

        int64_t start = month_start(database, month);

        // Is it time to look at a row of 1.19.0: every row was read that counts for its server, and none of them is older than what was seen
        auto may_look = [&measured](const Kept &kept, const ansekai::usage::Told &one) { return measured.whole && one.sure && one.at >= kept.seen_at; };

        for (const auto &[account, told] : measured.accounts)
        {
            const auto &before = known[account];

            // Most accounts did nothing since the last time, only those that did are written, and once each row of 1.19.0
            auto is_new = [&](const auto &item)
            {
                auto old = before.find(item.first);

                Step step = step_of(servers, item.first, old == before.end() ? std::nullopt : std::optional<Kept>(old->second), item.second);

                return (old != before.end() && !old->second.joined && may_look(old->second, item.second)) || (step.more.any() && !step.late);
            };

            if (std::ranges::none_of(told, is_new))
            {
                continue;
            }

            Transaction transaction(database);
            bool apart_now = false;

            ansekai::db::line_up(database, "use:" + account);

            // Payments that end meanwhile wait for this one account
            if (database.query("SELECT 1 FROM billing_spans WHERE id = $1 AND ended_at IS NULL FOR SHARE", {std::to_string(span.id)}).empty())
            {
                return;
            }

            for (const auto &[server, one] : told)
            {
                auto kept = kept_of(database, account, month, server);
                bool old = kept && !kept->joined;
                bool look = old && may_look(*kept, one);

                if (look)
                {
                    apart_now = mend(database, servers, server, month, *kept, one) || apart_now;
                }

                Step step = step_of(servers, server, kept, one);
                int64_t membership = membership_of(servers, server, one);

                if (!look && (!step.more.any() || step.late))
                {
                    continue;
                }

                if (!kept)
                {
                    kept = Kept{.seen = {}, .seen_at = start, .counted = json::object(), .joined = membership};
                }

                // The rest of a membership that is over was used before the one of now began, whatever that one told since
                int64_t since = membership == 0 && servers.joined.contains(server) ? std::max(kept->seen_at, servers.told_before(server)) : std::max(step.begins ? start : kept->seen_at, servers.known(server));

                // A server that told everything since then had nothing new for this account until it did
                if (step.more.any() && !step.late && has_price(span, server, since))
                {
                    Use priced = kept->counted.contains(span.environment) ? ansekai::usage::use_from(kept->counted[span.environment]) : Use{};

                    kept->counted[span.environment] = ansekai::usage::use_json(priced + step.more);
                }

                apart_now = apart_now || step.begins;

                Use seen = step.begins ? one.use : step.late ? kept->seen : kept->seen.most(one.use);
                int64_t seen_at = step.begins ? one.at : std::max(kept->seen_at, one.at);
                std::string joined = std::to_string(step.begins ? membership : membership_of(servers, server, *kept));

                database.query("INSERT INTO overage_use (user_id, month, server, seen, seen_at, counted, joined, joined_for) VALUES ($1, $2, $3, $4::jsonb, $5, $6::jsonb, $7::bigint, CASE WHEN $7::bigint IS NOT NULL THEN $5::bigint END) "
                               "ON CONFLICT (user_id, month, server) DO UPDATE SET seen = EXCLUDED.seen, seen_at = EXCLUDED.seen_at, counted = EXCLUDED.counted, joined = EXCLUDED.joined, joined_for = EXCLUDED.joined_for",
                               {account, month, server, ansekai::usage::use_json(seen).dump(), std::to_string(seen_at), kept->counted.dump(), old && !look ? ansekai::db::Value() : ansekai::db::Value(joined)});
            }

            transaction.commit();

            if (apart_now)
            {
                std::scoped_lock lock(moved_mutex);

                moved.insert(account);
            }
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
    std::vector<std::string> months = open_months(database); // All that is charged: the oldest one too, this may be the first look at it after an update or a time away
    std::vector<std::string> accounts;
    std::map<std::string, int64_t> told = until.value_or(std::map<std::string, int64_t>{});
    std::map<std::string, int64_t> newest; // Of members from before servers told until when
    static std::set<std::string> last_members;
    static bool came_or_left = false; // Kept until a round came to its end, one that fails in the middle is done again
    std::set<std::string> members;

    for (const auto &[name, joined] : servers.joined)
    {
        members.insert(name);
    }

    // The rows of one that left may be read by nobody anymore
    came_or_left = std::exchange(last_members, members) != members || came_or_left;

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

    {
        std::scoped_lock lock(moved_mutex);

        moved.insert(apart.begin(), apart.end());
    }

    return std::exchange(came_or_left, false) || opens || waiting != waited;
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

    Servers servers = servers_of(database);

    for (const std::string &month : open_months(database))
    {
        note(database, *span, {user_id}, month, ansekai::usage::measure(database, {user_id}, month), servers);
    }
}

/**
 * Accounts whose limits have to follow
 */
void ansekai::billing::counted::for_moved(const std::function<void(const std::string &)> &refresh)
{
    std::set<std::string> accounts;
    std::exception_ptr failed;

    {
        std::scoped_lock lock(moved_mutex);

        accounts = moved;
    }

    // Off the list before its turn: what moves meanwhile is on it again. One that fails is too, and holds up none behind it
    for (const std::string &account : accounts)
    {
        {
            std::scoped_lock lock(moved_mutex);

            moved.erase(account);
        }

        try
        {
            refresh(account);
        }
        catch (...)
        {
            std::scoped_lock lock(moved_mutex);

            moved.insert(account);
            failed = std::current_exception();
        }
    }

    if (failed)
    {
        std::rethrow_exception(failed);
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
    Servers servers = servers_of(database);
    auto waiting = waiting_of(span, servers);
    Rows known = std::exchange(t_rows, {});
    bool asked = known.asked && known.user == user_id && known.month == month;
    std::optional<std::set<std::string>> out = asked ? std::move(known.servers) : std::nullopt; // Servers that left and still have a row everybody reads
    bool any_gone = false;
    bool unknown = false; // ScyllaDB didn't say which rows are read, the next round asks again

    // Do the servers still read the rows that were seen of it. The ones of a server that is out, and of one that had the name before the present server and signed
    // nothing, aren't
    auto is_read = [&](const std::string &server, const std::optional<int64_t> &joined)
    {
        auto member = servers.joined.find(server);

        if (server == kHere || (member != servers.joined.end() && joined.value_or(member->second) == member->second) || !ansekai::scylla::connected())
        {
            return true;
        }

        if (!out && !asked && database.transaction_depth > 0)
        {
            t_rows = {.user = user_id, .month = month, .missing = true};
        }
        else if (!out && !asked)
        {
            out = rows_of(user_id, month);
        }

        unknown = unknown || !out;

        return !out || out->contains(server);
    };

    for (const std::string &name : waiting)
    {
        rest.waiting[name] = {};
    }

    for (const auto &row : database.query("SELECT server, seen::text, (counted -> $3)::text, CASE WHEN joined_for = seen_at THEN joined END FROM overage_use WHERE user_id = $1 AND month = $2", {user_id, month, span.environment}))
    {
        Use counted = row[2] ? ansekai::usage::use_from(ansekai::core::stored_json(*row[2])) : Use{};

        if (waiting.contains(*row[0]))
        {
            rest.waiting[*row[0]] = counted;
        }
        else
        {
            Use seen = is_read(*row[0], row[3] ? std::optional<int64_t>(std::stoll(*row[3])) : std::nullopt) ? ansekai::usage::use_from(ansekai::core::stored_json(*row[1])) : Use{};
            Use gone = counted.above(seen);

            rest.seen[*row[0]] = seen;
            rest.free[*row[0]] = seen.above(counted);
            rest.with_gone[*row[0]] = seen + gone;
            any_gone = any_gone || gone.any();
        }
    }

    {
        std::scoped_lock lock(moved_mutex);

        any_gone || unknown ? static_cast<void>(apart.insert(user_id)) : static_cast<void>(apart.erase(user_id));
    }

    return rest;
}

/**
 * Ask ScyllaDB before the account is held
 */
void ansekai::billing::counted::ask_rows()
{
    // Without an answer every row counts as read
    t_rows.servers = rows_of(t_rows.user, t_rows.month);
    t_rows.missing = false;
    t_rows.asked = true;
}

/**
 * Was the last count made without what ScyllaDB knows
 */
bool ansekai::billing::counted::lacks_rows()
{
    return t_rows.missing;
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
