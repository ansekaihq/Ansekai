#include "ansekai/billing/counted.hpp"

#include "ansekai/billing/steps.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/protocol.hpp"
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
#include <vector>

/**
 * Usings
 */
using ansekai::billing::counted::Rest;
using ansekai::billing::counted::Span;
using ansekai::billing::steps::Kept;
using ansekai::billing::steps::Servers;
using ansekai::billing::steps::Step;
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::usage::Use;
using json = nlohmann::json;
namespace steps = ansekai::billing::steps;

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

    std::string clock_text(int64_t at)
    {
        return std::format("{:%Y-%m-%d %H:%M} UTC", std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::time_point(std::chrono::milliseconds(at))));
    }

    int64_t joined_of(const Servers &servers, const std::string &server)
    {
        auto joined = servers.joined.find(server);

        return joined == servers.joined.end() ? 0 : joined->second;
    }

    // The servers as they are now, this one under its own name
    Servers servers_of(Database &database)
    {
        Servers servers{.here = ansekai::site::settings()->node_name, .until = {}, .joined = {}, .again = {}};
        std::set<std::string> counting;

        for (const auto &row : database.query("SELECT name, (extract(epoch FROM joined_at) * 1000)::bigint FROM network_members"))
        {
            servers.joined[*row[0]] = std::stoll(*row[1]);
        }

        // A server that joined again under its name is another one, its first whole round is still to come
        for (const auto &row : database.query("SELECT server, told_at, counts_from FROM billing_servers"))
        {
            servers.until[*row[0]] = std::stoll(*row[1]);

            if (row[2] && std::stoll(*row[2]) >= joined_of(servers, *row[0]))
            {
                counting.insert(*row[0]);
            }
        }

        if (ansekai::usage::shared::over_main())
        {
            servers.counting = std::move(counting);
        }

        for (const auto &row : database.query("SELECT name FROM network_forgotten UNION SELECT name FROM network_removed"))
        {
            servers.again.insert(*row[0]);
        }

        return servers;
    }

    steps::Paid paid_of(const Span &span)
    {
        return {span.environment, span.started, ms(margin)};
    }

    bool has_price(const Span &span, const Servers &servers, const std::string &server, int64_t since)
    {
        return steps::has_price(paid_of(span), servers, server, since);
    }

    std::set<std::string> waiting_of(const Span &span, const Servers &servers)
    {
        std::set<std::string> waiting;

        for (const auto &[name, joined] : servers.joined)
        {
            if (name != servers.here && !has_price(span, servers, name, servers.known(name)))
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

    // A row of overage_use from this column on: seen, seen_at, counted, joined
    #define ANSEKAI_KEPT_COLUMNS "seen::text, seen_at, counted::text, CASE WHEN joined_for = seen_at THEN joined END"

    Kept kept_from(const ansekai::db::Row &row, std::size_t first)
    {
        Kept kept{ansekai::usage::use_from(ansekai::core::stored_json(*row[first])), std::stoll(*row[first + 1]), ansekai::core::stored_json(*row[first + 2]),
                  row[first + 3] ? std::optional<int64_t>(std::stoll(*row[first + 3])) : std::nullopt};

        if (!kept.counted.is_object())
        {
            kept.counted = json::object();
        }

        return kept;
    }

    // The rows of an account by server. Those of this one are one row, whichever release wrote them
    std::map<std::string, Kept> folded(std::map<std::string, Kept> rows, const Servers &servers)
    {
        auto unnamed = rows.find("");

        if (servers.here.empty() || unnamed == rows.end())
        {
            return rows;
        }

        auto named = rows.find(servers.here);
        auto kept = steps::fold(named == rows.end() ? std::nullopt : std::optional(named->second), unnamed->second, joined_of(servers, servers.here));

        rows.erase(unnamed);

        if (kept)
        {
            rows[servers.here] = std::move(*kept);
        }

        return rows;
    }

    std::map<std::string, Kept> rows_kept(Database &database, const std::string &account, const std::string &month, const Servers &servers)
    {
        std::map<std::string, Kept> rows;

        for (const auto &row : database.query("SELECT server, " ANSEKAI_KEPT_COLUMNS " FROM overage_use WHERE user_id = $1 AND month = $2", {account, month}))
        {
            rows.emplace(*row[0], kept_from(row, 1));
        }

        return folded(std::move(rows), servers);
    }

    // Write a row, and for this server the one beside it that the release before reads
    void keep(Database &database, const std::string &account, const std::string &month, const std::string &server, const Kept &kept, const Servers &servers)
    {
        auto write = [&](const std::string &name, const Kept &row)
        {
            database.query("INSERT INTO overage_use (user_id, month, server, seen, seen_at, counted, joined, joined_for) VALUES ($1, $2, $3, $4::jsonb, $5, $6::jsonb, $7::bigint, CASE WHEN $7::bigint IS NOT NULL THEN $5::bigint END) "
                           "ON CONFLICT (user_id, month, server) DO UPDATE SET seen = EXCLUDED.seen, seen_at = EXCLUDED.seen_at, counted = EXCLUDED.counted, joined = EXCLUDED.joined, joined_for = EXCLUDED.joined_for",
                           {account, month, name, ansekai::usage::use_json(row.seen).dump(), std::to_string(row.seen_at), row.counted.dump(), row.joined ? ansekai::db::Value(std::to_string(*row.joined)) : ansekai::db::Value()});
        };

        write(server, kept);

        if (server == servers.here && !server.empty())
        {
            write("", steps::unnamed(kept));
        }
    }

    // Is this server still called what the caller read its numbers under. It holds the name until the transaction ends
    bool same_name(Database &database, const Servers &servers)
    {
        return *database.query("SELECT node_name FROM site_settings FOR SHARE").front()[0] == servers.here;
    }

    // The rows a release before this wrote for this server get its name, once after each start. Another main could take them for its own otherwise
    void name_rows(Database &database, const Servers &servers)
    {
        if (servers.here.empty())
        {
            return;
        }

        int64_t joined = joined_of(servers, servers.here);

        for (const auto &row : database.query("SELECT user_id, month, " ANSEKAI_KEPT_COLUMNS " FROM overage_use WHERE server = ''"))
        {
            if (!steps::to_fold(kept_from(row, 2), joined))
            {
                continue;
            }

            Transaction transaction(database);

            ansekai::db::line_up(database, "use:" + *row[0]);

            // Read again with the account held
            auto rows = same_name(database, servers) ? rows_kept(database, *row[0], *row[1], servers) : std::map<std::string, Kept>{};

            if (auto kept = rows.find(servers.here); kept != rows.end())
            {
                keep(database, *row[0], *row[1], servers.here, kept->second, servers);
            }

            transaction.commit();
        }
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

        if (joined == servers.joined.end() || server == servers.here)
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

    // Servers that told more of an account in a month than they should, until the admin said what becomes of it. Over the main nobody hears that use, but the same
    // server tells it to a ScyllaDB that was set later: it is on no bill and in no limit there either
    std::set<std::pair<std::string, std::string>> undecided_of(Database &database, const std::vector<std::string> &accounts, const std::string &month)
    {
        std::set<std::pair<std::string, std::string>> undecided;

        if (ansekai::usage::shared::over_main())
        {
            return undecided;
        }

        for (const auto &row : database.query("SELECT account, server FROM usage_apart WHERE kind = $1 AND decided IS NULL", {month}))
        {
            if (std::ranges::find(accounts, *row[0]) != accounts.end())
            {
                undecided.emplace(*row[0], *row[1]);
            }
        }

        return undecided;
    }

    // Keep what servers told of accounts, and count what is new of it when payments ran since the last time
    void note(Database &database, const Span &span, const std::vector<std::string> &accounts, const std::string &month, const ansekai::usage::Measured &measured, const Servers &servers)
    {
        std::map<std::string, std::map<std::string, Kept>> known;
        std::string list = "{";

        for (const std::string &account : accounts)
        {
            list += (list.size() > 1 ? "," : "") + account;
        }

        for (const auto &row : database.query("SELECT user_id, server, " ANSEKAI_KEPT_COLUMNS " FROM overage_use WHERE user_id = ANY($1::uuid[]) AND month = $2", {list + "}", month}))
        {
            known[*row[0]].emplace(*row[1], kept_from(row, 2));
        }

        for (auto &[account, rows] : known)
        {
            rows = folded(std::move(rows), servers);
        }

        int64_t start = month_start(database, month);
        auto undecided = undecided_of(database, accounts, month);

        // The admin threw use of the server away, and it told less since: what it took back was never used, so it is nothing that was seen. The same use counts when it
        // comes, and nobody has room for it
        auto took_back = [](const Kept &kept, const ansekai::usage::Told &one) { return one.at_most && kept.seen.above(*one.at_most).any(); };

        // Is it time to look at a row of 1.19.0: every row was read that counts for its server, and none of them is older than what was seen
        auto may_look = [&measured](const Kept &kept, const ansekai::usage::Told &one) { return measured.whole && one.sure && one.at >= kept.seen_at; };

        for (const auto &[account, all] : measured.accounts)
        {
            const auto &before = known[account];
            auto told = all;

            std::erase_if(told, [&](const auto &item) { return undecided.contains({account, item.first}); });

            // Most accounts did nothing since the last time, only those that did are written, and once each row of 1.19.0
            auto is_new = [&](const auto &item)
            {
                auto old = before.find(item.first);

                Step step = steps::step_of(servers, item.first, old == before.end() ? std::nullopt : std::optional<Kept>(old->second), item.second);

                return (old != before.end() && ((!old->second.joined && may_look(old->second, item.second)) || took_back(old->second, item.second))) || (step.more.any() && !step.late);
            };

            if (std::ranges::none_of(told, is_new))
            {
                continue;
            }

            Transaction transaction(database);
            bool apart_now = false;

            ansekai::db::line_up(database, "use:" + account);

            // Payments that end meanwhile wait for this one account, and so does another name of this server
            if (database.query("SELECT 1 FROM billing_spans WHERE id = $1 AND ended_at IS NULL FOR SHARE", {std::to_string(span.id)}).empty() || !same_name(database, servers))
            {
                return;
            }

            auto rows = rows_kept(database, account, month, servers);

            for (const auto &[server, one] : told)
            {
                auto found = rows.find(server);
                std::optional<Kept> kept = found == rows.end() ? std::nullopt : std::optional(found->second);
                bool old = kept && !kept->joined;
                bool look = old && may_look(*kept, one);
                bool less = kept && took_back(*kept, one);

                if (look)
                {
                    apart_now = mend(database, servers, server, month, *kept, one) || apart_now;
                }

                if (less)
                {
                    kept->seen = kept->seen.with(*one.at_most, [](double first, double second) { return std::min(first, second); });
                }

                Step step = steps::step_of(servers, server, kept, one);

                if (!look && !less && (!step.more.any() || step.late))
                {
                    continue;
                }

                Kept now = steps::count(servers, server, kept, one, start, paid_of(span));

                // A row of 1.19.0 that nobody could look at yet doesn't say whose it is
                if (old && !look)
                {
                    now.joined.reset();
                }

                apart_now = apart_now || step.begins || less;
                keep(database, account, month, server, now, servers);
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

    // In a network that shares over its main: a server that never told anything counts once a whole round of it was seen, and what it used until then is free.
    // Before that the rules of the accounts leave it out for a round, so nobody is held back for use that is about to be free
    void start_counting(Database &database, const Servers &servers, const std::map<std::string, int64_t> &told, const std::set<std::string> &left_out)
    {
        for (const auto &[name, until] : told)
        {
            if (until == 0 || servers.counts(name))
            {
                continue;
            }

            // What it told as the server that had its name before says nothing about this one, and the others don't hear its rows until it counts
            if (!left_out.contains(name) || until < joined_of(servers, name))
            {
                database.query("UPDATE billing_servers SET counts_from = NULL WHERE server = $1 AND counts_from IS NOT NULL", {name});
                continue;
            }

            Transaction transaction(database);

            // The server may be telling right now
            ansekai::db::line_up(database, "usage of " + name);
            database.query("UPDATE billing_servers SET counts_from = $2 WHERE server = $1", {name, std::to_string(until)});
            // The others hear its rows from now on, whenever they came here
            database.query("UPDATE usage_told SET taken_at = (extract(epoch FROM clock_timestamp()) * 1000)::bigint WHERE server = $1", {name});
            transaction.commit();
            std::cerr << "the use of accounts on " << name << " counts since " << clock_text(until) << ", what was used there before is free" << std::endl;
        }
    }

    // The admins hear of a server whose use isn't counted for long. One that is dead has a notice of its own. Without payments nothing has a price, the space of a
    // plan counts over all servers all the same
    void tell_late(const std::optional<Span> &span, const Servers &servers, const std::set<std::string> &waiting, int64_t now, int64_t heard_since)
    {
        static std::set<std::string> members;

        auto health = ansekai::network::gossip::health();
        bool over_main = ansekai::usage::shared::over_main();

        // One that left has nothing to tell anymore
        for (const std::string &name : members)
        {
            if (!servers.joined.contains(name))
            {
                ansekai::site::alerts::clear("billing " + name);
            }
        }

        members.clear();

        for (const auto &[name, joined] : servers.joined)
        {
            members.insert(name);

            auto member = health.find(name);
            bool alive = member != health.end() && member->second.status == "alive";
            auto told = servers.until.find(name);
            // What a server told that had the name before says nothing about this one
            int64_t until = told == servers.until.end() || told->second < joined ? 0 : told->second;
            bool waits = waiting.contains(name);
            // One that told everything before and says nothing anymore: its use is charged later, nobody knows it now
            bool silent = !waits && !ansekai::usage::shared::from_before(name) && now - std::max(until, heard_since) > ms(late);

            if (name == servers.here || (!waits && !silent))
            {
                ansekai::site::alerts::clear("billing " + name);
                continue;
            }

            if (!alive || now - std::max({span ? *span->started : 0, joined, over_main ? heard_since : 0}) <= ms(late))
            {
                continue;
            }

            std::string title = "The use of accounts on " + name + " isn't counted";
            std::string own = ansekai::network::protocol::software();
            bool older = ansekai::network::protocol::is_older(member->second.software, own);
            std::string until_then = silent && !span ? " Until it does, the room of a plan goes by the last numbers it told."
                                     : !span         ? " Until it does, the plan of an account has its whole room there once more."
                                     : silent        ? " What is used there meanwhile is charged once it comes."
                                                     : " Nothing used there is charged or held back until it does.";
            std::string since = until == 0 ? " never told this server" : " didn't tell this server since " + clock_text(until);

            if (!over_main)
            {
                ansekai::site::alerts::raise("billing " + name, title,
                                             "It didn't tell ScyllaDB what it counted since " + (silent ? clock_text(std::max(until, joined)) : "payments started at " + clock_text(*span->started)) + "." + until_then +
                                                 " Look at its connection to ScyllaDB on the Network page: every server needs ANSEKAI_SCYLLA_HOSTS in its settings.");
            }
            else if (until == 0 && older)
            {
                ansekai::site::alerts::raise("billing " + name, title,
                                             name + " runs " + member->second.software + " and this server " + own + ": an older release doesn't tell the main what accounts use there. Update " + name +
                                                 " to the release of this server, nothing else is missing and no ScyllaDB is needed." + until_then);
            }
            else
            {
                ansekai::site::alerts::raise("billing " + name, title,
                                             name + since + " what accounts use there, although the two hear each other. " +
                                                 (older ? "It runs " + member->second.software + " and this server " + own + ", update it. No ScyllaDB is needed."
                                                        : "No ScyllaDB is needed for it, see journalctl -u ansekai-backend on " + name + ".") +
                                                 until_then);
            }
        }
    }

    // Since when this server could hear the others: it started, or ScyllaDB answered again. Whoever is silent is so from then on, the servers of a network are
    // updated one after the other and this one first
    int64_t heard_since(bool whole, int64_t now)
    {
        static int64_t since = now_ms();

        since = whole ? since : now;

        return since;
    }

    // While payments are off nobody is measured, a server that tells nothing is looked for all the same
    void look_for_late(Database &database)
    {
        int64_t now = now_ms();
        Servers servers = servers_of(database);
        std::set<std::string> waiting;

        servers.until = ansekai::usage::told_until().value_or(std::map<std::string, int64_t>{});

        for (const auto &[name, joined] : servers.joined)
        {
            // With ScyllaDB the page Network says how each server is connected, and nothing is charged
            if (!ansekai::usage::shared::over_main())
            {
                servers.until[name] = now;
            }
            else if (!servers.until.contains(name))
            {
                waiting.insert(name);
            }
        }

        tell_late(std::nullopt, servers, waiting, now, heard_since(true, now));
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
    if (ended && ended->started && ansekai::scylla::enabled() && servers_of(database).joined.size() > 1 && now_ms() - ended->measured > ms(late))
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

    if (!span && (last_span != 0 || std::chrono::steady_clock::now() >= next))
    {
        last_span = 0;
        next = std::chrono::steady_clock::now() + every;
        look_for_late(database);
    }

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

    if (static bool named = false; !named)
    {
        name_rows(database, servers);
        named = true;
    }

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
        if (name != servers.here)
        {
            members.insert(name);
        }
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

    // Under both names, like its rows
    told[servers.here] = began;
    told[""] = began;
    keep_until(database, told);

    static std::set<std::string> left_out; // Of the rules, since the round before this one

    if (servers.counting)
    {
        start_counting(database, servers, told, left_out);
        database.query("UPDATE billing_servers SET counts_from = $2 WHERE server = $1 AND counts_from IS NULL", {servers.here, std::to_string(began)});
    }

    servers = servers_of(database);

    auto waiting = waiting_of(*span, servers);

    left_out = waiting;

    tell_late(span, servers, waiting, began, heard_since(whole, began));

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
 * Another name of this server
 */
void ansekai::billing::counted::rename(Database &database, const std::string &from, const std::string &to)
{
    // Before the rows: whoever measures an account holds the name and then its row
    database.query("SELECT 1 FROM site_settings FOR UPDATE");

    Servers before = servers_of(database);
    Servers after = before;

    before.here = from;
    after.here = to;
    after.joined[to] = joined_of(before, from);

    for (const auto &row : database.query("SELECT DISTINCT user_id, month FROM overage_use WHERE server IN ('', $1)", {from}))
    {
        auto rows = rows_kept(database, *row[0], *row[1], before);
        auto named = rows.find(from);

        if (named == rows.end())
        {
            continue;
        }

        auto there = rows.find(to);

        keep(database, *row[0], *row[1], to, steps::renamed(named->second, there == rows.end() ? std::nullopt : std::optional(there->second)), after);
        database.query("DELETE FROM overage_use WHERE user_id = $1 AND month = $2 AND server = $3", {*row[0], *row[1], from});
    }

    database.query("DELETE FROM billing_servers WHERE server = $1", {to});
    database.query("UPDATE billing_servers SET server = $2 WHERE server = $1", {from, to});
    // Rows it signed under the old name are of nobody, it tells all of them again
    database.query("DELETE FROM usage_told WHERE server = $1", {from});
}

/**
 * Use without a price
 */
void ansekai::billing::counted::write_off(Database &database, const std::string &user_id, const std::string &month, const std::string &server, const Use &use, int64_t told_at)
{
    Transaction transaction(database);

    ansekai::db::line_up(database, "use:" + user_id);

    Servers servers = servers_of(database);
    auto rows = rows_kept(database, user_id, month, servers);
    auto found = rows.find(server);
    Kept kept = found != rows.end() ? found->second : Kept{.seen = {}, .seen_at = month_start(database, month), .counted = json::object(), .joined = joined_of(servers, server)};

    kept.joined = steps::membership_of(servers, server, kept);
    kept.seen = kept.seen.most(use);
    kept.seen_at = std::max(kept.seen_at, std::min(told_at, now_ms()));
    keep(database, user_id, month, server, kept, servers);
    transaction.commit();
}

/**
 * Had use a price when it came
 */
bool ansekai::billing::counted::had_price(Database &database, const std::string &server, int64_t since)
{
    auto span = running(database);
    auto counts = database.query("SELECT 1 FROM billing_servers WHERE server = $1 AND counts_from <= $2::bigint", {server, std::to_string(since)});

    return span && !counts.empty() && has_price(*span, servers_of(database), server, since);
}

/**
 * Limits that follow
 */
void ansekai::billing::counted::refresh_later(const std::string &user_id)
{
    std::scoped_lock lock(moved_mutex);

    moved.insert(user_id);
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

    // What a release before this counted for this server under no name is a part of it
    for (const auto &row : database.query("SELECT CASE WHEN server = '' THEN $4 ELSE server END, (counted -> $3)::text FROM overage_use WHERE user_id = $1 AND month = $2 AND counted ? $3",
                                          {user_id, month, environment, ansekai::site::settings()->node_name}))
    {
        servers[*row[0]] = servers[*row[0]] + ansekai::usage::use_from(ansekai::core::stored_json(*row[1]));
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

        if (server == servers.here || (member != servers.joined.end() && steps::same_membership(joined.value_or(member->second), member->second)) || !ansekai::usage::shared::ready())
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

    for (const auto &[account, server] : undecided_of(database, {user_id}, month))
    {
        waiting.insert(server);
    }

    for (const std::string &name : waiting)
    {
        rest.waiting[name] = {};
    }

    for (const auto &[server, kept] : rows_kept(database, user_id, month, servers))
    {
        Use counted = kept.counted.contains(span.environment) ? ansekai::usage::use_from(kept.counted[span.environment]) : Use{};

        if (waiting.contains(server))
        {
            rest.waiting[server] = counted;
        }
        else
        {
            Use seen = is_read(server, kept.joined) ? kept.seen : Use{};
            Use gone = counted.above(seen);

            rest.seen[server] = seen;
            rest.free[server] = seen.above(counted);
            rest.with_gone[server] = seen + gone;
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
