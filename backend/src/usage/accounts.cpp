#include "ansekai/usage/usage.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/member_store.hpp"
#include "ansekai/usage/shared.hpp"
#include "ansekai/usage/spend.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <map>
#include <set>
#include <utility>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::scylla::Uuid;
using ansekai::usage::AccountBytes;
using ansekai::usage::OverPlan;
using ansekai::usage::member_store::Outcome;
using Clock = std::chrono::steady_clock;
namespace shared = ansekai::usage::shared;

/**
 * Constants
 */
constexpr std::chrono::seconds kSharePeriod(2);   // How often a server tells and learns, and so how far a soft limit can be passed
constexpr std::chrono::seconds kMainPeriod(5);    // The same in a network that shares over its main
constexpr std::chrono::seconds kStaleAfter(15);   // Numbers older than this mean that ScyllaDB or the main stopped answering
constexpr std::chrono::seconds kRewritePeriod(60); // Every row is written again now and then, a change that got lost comes back
constexpr std::chrono::seconds kMonthPeriod(30);
constexpr std::size_t kAccountsPerQuery = 100;
constexpr double kMostBytes = 1e15; // No account keeps more on a server, a number without an end is none

namespace
{
    // What an account keeps on the other servers, and what it kept here at that moment
    struct Elsewhere
    {
        AccountBytes others = {0, 0};
        AccountBytes here = {0, 0};
        int64_t servers = 1; // Servers with a row of the account, this one included
        Clock::time_point fetched = {};
    };

    std::mutex mutex;
    std::map<std::string, Elsewhere> elsewhere;
    std::atomic<int64_t> shared_at = 0;

    AccountBytes local_bytes(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT storage_bytes, file_bytes FROM users WHERE id = $1", {user_id});

        // The cache on disk is part of the cloud saves
        return rows.empty() ? AccountBytes{0, 0} : AccountBytes{std::stoll(*rows.front()[0]) + ansekai::cache::disk_bytes(user_id), std::stoll(*rows.front()[1])};
    }

    int64_t bytes_of(double number)
    {
        return static_cast<int64_t>(std::min(number, kMostBytes));
    }

    // What the signed rows of the other servers say that an account keeps there. A server that went back to a build that signs nothing still has its last one,
    // the row it writes now takes its place
    std::map<std::string, AccountBytes> kept_by(const shared::Heard &nodes)
    {
        std::map<std::string, AccountBytes> kept;

        for (const auto &[node, row] : nodes)
        {
            kept[node] = {bytes_of(shared::number(row.numbers, "storage")), bytes_of(shared::number(row.numbers, "files"))};
        }

        return kept;
    }

    AccountBytes sum_of(const std::map<std::string, AccountBytes> &nodes)
    {
        AccountBytes sum = {0, 0};

        for (const auto &[node, bytes] : nodes)
        {
            sum.storage += bytes.storage;
            sum.files += bytes.files;
        }

        return sum;
    }

    // Write the row of this server for every account that changed, the whole number every time
    std::map<std::string, AccountBytes> tell(Database &database, const std::string &self, std::map<std::string, AccountBytes> &written, bool everything)
    {
        std::map<std::string, AccountBytes> here;

        for (const auto &row : database.query("SELECT u.id, u.storage_bytes, u.file_bytes FROM users u "
                                              "WHERE EXISTS (SELECT 1 FROM games g WHERE g.owner_id = u.id AND (g.home = '' OR g.home = $1))",
                                              {self}))
        {
            AccountBytes bytes = {std::stoll(*row[1]) + ansekai::cache::disk_bytes(*row[0]), std::stoll(*row[2])};
            auto last = written.find(*row[0]);

            here[*row[0]] = bytes;

            if (!everything && last != written.end() && last->second.storage == bytes.storage && last->second.files == bytes.files)
            {
                continue;
            }

            // Members from before signed rows read the first table until the whole network is updated
            if (shared::tell(*row[0], shared::kSaves, {{"storage", bytes.storage}, {"files", bytes.files}}) &&
                (shared::over_main() || ansekai::scylla::query("INSERT INTO account_usage (account, node, storage_bytes, file_bytes, updated_at) VALUES (?, ?, ?, ?, toTimestamp(now()))",
                                       {Uuid{*row[0]}, self, bytes.storage, bytes.files})))
            {
                written[*row[0]] = bytes;
            }
        }

        return here;
    }

    // Read the rows of every account with games here, on the main of every account, a hundred at a time
    // False when ScyllaDB didn't answer for some of them
    bool learn(Database &database, const std::string &self, const std::map<std::string, AccountBytes> &here)
    {
        bool answered = true;

        std::vector<std::string> accounts;

        for (const auto &row : database.query("SELECT DISTINCT owner_id::text FROM games"))
        {
            accounts.push_back(*row[0]);
        }

        for (std::size_t start = 0; start < accounts.size(); start += kAccountsPerQuery)
        {
            std::size_t end = std::min(accounts.size(), start + kAccountsPerQuery);
            std::string marks;
            std::vector<ansekai::scylla::Value> values;

            for (std::size_t index = start; index < end; index++)
            {
                marks += marks.empty() ? "?" : ", ?";
                values.push_back(Uuid{accounts[index]});
            }

            // The table from before signed rows, a network without ScyllaDB never had it
            auto rows = shared::over_main() ? std::optional<ansekai::scylla::Rows>(ansekai::scylla::Rows{})
                                            : ansekai::scylla::query("SELECT account, node, storage_bytes, file_bytes, updated_at FROM account_usage WHERE account IN (" + marks + ")", values);
            auto heard = shared::heard({accounts.begin() + static_cast<std::ptrdiff_t>(start), accounts.begin() + static_cast<std::ptrdiff_t>(end)}, shared::kSaves);

            if (!rows || !heard)
            {
                answered = false;
                continue;
            }

            std::map<std::string, Elsewhere> found;
            auto now = Clock::now();

            for (std::size_t index = start; index < end; index++)
            {
                auto local = here.find(accounts[index]);

                found[accounts[index]] = {.here = local != here.end() ? local->second : AccountBytes{0, 0}, .servers = shared::over_main() && local != here.end() ? 1 : 0, .fetched = now};
            }

            std::map<std::string, std::map<std::string, AccountBytes>> kept;

            for (const auto &[id, nodes] : *heard)
            {
                kept[id] = kept_by(nodes);
            }

            for (const auto &row : *rows)
            {
                if (*row[1] == self)
                {
                    found[*row[0]].servers++;
                }
                else if (shared::from_before(*row[1], shared::number(row[4])))
                {
                    kept[*row[0]][*row[1]] = {bytes_of(shared::number(row[2])), bytes_of(shared::number(row[3]))};
                }
            }

            for (const auto &[id, nodes] : kept)
            {
                Elsewhere &account = found[id];

                account.servers += static_cast<int64_t>(nodes.size());
                account.others = sum_of(nodes);
            }

            std::scoped_lock lock(mutex);

            for (auto &[account, numbers] : found)
            {
                numbers.servers = std::max<int64_t>(numbers.servers, 1);
                elsewhere[account] = numbers;
            }
        }

        return answered;
    }

    // Is another server in the network. Once the last one left, nothing is kept elsewhere
    bool has_others(Database &database, const std::string &self)
    {
        if (ansekai::scylla::enabled() || !database.query("SELECT 1 FROM network_members WHERE name <> $1 LIMIT 1", {self}).empty())
        {
            return true;
        }

        std::scoped_lock lock(mutex);

        elsewhere.clear();

        return false;
    }

    // The months of the bill, this one and the last one, so a server that was away tells its month when it is back
    void tell_months(Database &database, const std::string &self)
    {
        int64_t began = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        bool told = true;
        auto rows = database.query(
            "WITH parts AS ("
            "SELECT game_id, month, runs, 0::bigint AS read_bytes, 0::bigint AS write_bytes, 0::bigint AS download_bytes, 0::bigint AS upload_bytes, "
            "0::bigint AS loop_byte_seconds FROM plugin_usage "
            "UNION ALL SELECT game_id, month, 0, read_bytes, write_bytes, 0, 0, 0 FROM realtime_usage "
            "UNION ALL SELECT game_id, month, 0, 0, 0, download_bytes, upload_bytes, 0 FROM storage_usage "
            "UNION ALL SELECT game_id, month, 0, 0, 0, 0, 0, byte_seconds FROM loop_usage) "
            "SELECT g.owner_id, to_char(p.month, 'YYYY-MM'), sum(p.runs), sum(p.read_bytes), sum(p.write_bytes), sum(p.download_bytes), "
            "sum(p.upload_bytes), sum(p.loop_byte_seconds) "
            "FROM parts p JOIN games g ON g.id = p.game_id "
            "WHERE p.month >= (date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month')::date "
            "GROUP BY g.owner_id, p.month");

        std::map<std::pair<std::string, std::string>, nlohmann::json> months;

        // Loops and plugins in a table of their own
        for (const auto &row : database.query(
                 "WITH parts AS ("
                 "SELECT game_id, month, ticks, cpu_micros AS loop_cpu_micros, 0::bigint AS plugin_cpu_micros, 0::bigint AS plugin_byte_seconds FROM loop_usage "
                 "UNION ALL SELECT game_id, month, 0, 0, cpu_micros, byte_seconds FROM plugin_usage) "
                 "SELECT g.owner_id, to_char(p.month, 'YYYY-MM'), sum(p.ticks), sum(p.loop_cpu_micros), sum(p.plugin_cpu_micros), sum(p.plugin_byte_seconds) "
                 "FROM parts p JOIN games g ON g.id = p.game_id "
                 "WHERE p.month >= (date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month')::date "
                 "GROUP BY g.owner_id, p.month"))
        {
            months[{*row[0], *row[1]}].update({{"ticks", std::stoll(*row[2])}, {"loopCpuMicros", std::stoll(*row[3])}, {"pluginCpuMicros", std::stoll(*row[4])}, {"pluginByteSeconds", std::stoll(*row[5])}});

            if (shared::over_main())
            {
                continue;
            }

            ansekai::scylla::query("INSERT INTO monthly_compute (account, month, node, ticks, loop_cpu_micros, plugin_cpu_micros, plugin_byte_seconds, updated_at) "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?, toTimestamp(now()))",
                                   {Uuid{*row[0]}, *row[1], self, std::stoll(*row[2]), std::stoll(*row[3]), std::stoll(*row[4]), std::stoll(*row[5])});
        }

        for (const auto &row : rows)
        {
            months[{*row[0], *row[1]}].update({{"runs", std::stoll(*row[2])}, {"readBytes", std::stoll(*row[3])}, {"writeBytes", std::stoll(*row[4])}, {"downloadBytes", std::stoll(*row[5])},
                                               {"loopByteSeconds", std::stoll(*row[7])}});

            if (shared::over_main())
            {
                continue;
            }

            ansekai::scylla::query("INSERT INTO monthly_usage (account, month, node, runs, read_bytes, write_bytes, download_bytes, upload_bytes, loop_byte_seconds, updated_at) "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, toTimestamp(now()))",
                                   {Uuid{*row[0]}, *row[1], self, std::stoll(*row[2]), std::stoll(*row[3]), std::stoll(*row[4]), std::stoll(*row[5]),
                                    std::stoll(*row[6]), std::stoll(*row[7])});
        }

        // Mails are in no table of the months of before, only servers that know them price them
        for (const auto &row : database.query("SELECT g.owner_id, to_char(m.month, 'YYYY-MM'), sum(m.mails) FROM mail_usage m JOIN games g ON g.id = m.game_id "
                                              "WHERE m.month >= (date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month')::date GROUP BY g.owner_id, m.month"))
        {
            months[{*row[0], *row[1]}].update({{"mails", std::stoll(*row[2])}});
        }

        for (const auto &[key, numbers] : months)
        {
            told = shared::tell(key.first, key.second, numbers) && told;
        }

        // Every row went through: an account without one has used nothing here until then. Billing tells from it which use came while payments ran
        if (told)
        {
            shared::tell(shared::kEverybody, shared::kTold, {{"until", began}});
        }
    }
} // namespace

/**
 * The cloud saves an account may keep on this server
 */
int64_t ansekai::usage::account_limit(Database &, const std::string &user_id, std::string_view plan_id)
{
    const auto plan = ansekai::auth::plan_or_free(plan_id);
    std::scoped_lock lock(mutex);
    auto found = elsewhere.find(user_id);

    // Nothing heard about the account yet, it is soft, the plan counts
    if (found == elsewhere.end())
    {
        return plan.storage_bytes;
    }

    const Elsewhere &account = found->second;

    if (Clock::now() - account.fetched < kStaleAfter)
    {
        return std::max<int64_t>(plan.storage_bytes - account.others.total(), 0);
    }

    // Cut off from the others: an even part of what was left, as if every server could still be filling it
    int64_t left = std::max<int64_t>(plan.storage_bytes - account.others.total() - account.here.total(), 0);

    return account.here.total() + left / account.servers;
}

/**
 * Do the saves of an account fit its cloud saves
 */
bool ansekai::usage::saves_fit(Database &database, const std::string &user_id, std::string_view plan, int64_t saves)
{
    int64_t limit = account_limit(database, user_id, plan);
    int64_t over = saves + ansekai::cache::disk_bytes(user_id) - limit;

    return over <= 0 || (saves <= limit && ansekai::cache::make_room(user_id, over));
}

/**
 * What an account keeps everywhere
 */
AccountBytes ansekai::usage::account_totals(Database &database, const std::string &user_id)
{
    AccountBytes here = local_bytes(database, user_id);
    std::optional<AccountBytes> others;

    {
        std::scoped_lock lock(mutex);
        auto found = elsewhere.find(user_id);

        if (found != elsewhere.end())
        {
            others = found->second.others;
        }
    }

    // An account this server doesn't follow, like one with no game here, is asked about now
    if (!others && shared::ready())
    {
        std::string self = ansekai::site::settings()->node_name;
        auto rows = shared::over_main() ? std::nullopt : ansekai::scylla::query("SELECT node, storage_bytes, file_bytes, updated_at FROM account_usage WHERE account = ?", {Uuid{user_id}});
        auto heard = shared::heard({user_id}, shared::kSaves).value_or(std::map<std::string, shared::Heard>{});

        auto kept = kept_by(heard[user_id]);

        if (rows)
        {
            for (const auto &row : *rows)
            {
                if (*row[0] != self && shared::from_before(*row[0], shared::number(row[3])))
                {
                    kept[*row[0]] = {bytes_of(shared::number(row[1])), bytes_of(shared::number(row[2]))};
                }
            }
        }

        others = sum_of(kept);
    }

    return {here.storage + others.value_or(AccountBytes{0, 0}).storage, here.files + others.value_or(AccountBytes{0, 0}).files};
}

/**
 * Who keeps more than the plan has
 */
std::vector<OverPlan> ansekai::usage::over_plan(Database &database)
{
    std::vector<OverPlan> over;
    std::string self = ansekai::site::settings()->node_name;

    for (const auto &row : database.query("SELECT u.id, u.plan, u.storage_bytes + u.file_bytes FROM users u WHERE EXISTS (SELECT 1 FROM games g WHERE g.owner_id = u.id AND g.purged_at IS NULL)"))
    {
        const auto plan = ansekai::auth::plan_or_free(*row[1]);
        int64_t here = std::stoll(*row[2]) + ansekai::cache::disk_bytes(*row[0]);
        int64_t others = 0;

        {
            std::scoped_lock lock(mutex);
            auto found = elsewhere.find(*row[0]);

            others = found == elsewhere.end() ? 0 : found->second.others.total();
        }

        if (here + others > plan.storage_bytes)
        {
            over.push_back({*row[0], plan.id, here + others, plan.storage_bytes, {{self, here}}});
        }
    }

    std::ranges::sort(over, [](const OverPlan &one, const OverPlan &other) { return one.kept - one.limit > other.kept - other.limit; });

    // Where it lies, for as many as a page shows
    for (std::size_t index = 0; index < std::min(over.size(), kAccountsPerQuery) && shared::ready(); index++)
    {
        auto heard = shared::heard({over[index].account}, shared::kSaves).value_or(std::map<std::string, shared::Heard>{});

        for (const auto &[server, bytes] : kept_by(heard[over[index].account]))
        {
            over[index].servers[server] = bytes.total();
        }
    }

    return over;
}

/**
 * When a round of sharing last went through
 */
int64_t ansekai::usage::last_shared()
{
    return shared_at;
}

/**
 * Tell and learn, until the stop
 */
void ansekai::usage::share(std::stop_token stop, std::chrono::seconds spend_every)
{
    auto limits_checked = Clock::time_point{};

    std::mutex wait_mutex;
    std::condition_variable_any wake;
    std::map<std::string, AccountBytes> written;
    auto rewritten = Clock::now();
    auto months = Clock::time_point{};
    std::string name; // Of this server, what it told under another one is no row of it
    auto told_main = Clock::time_point{};

    while (!stop.stop_requested())
    {
        try
        {
            std::string self = ansekai::site::settings()->node_name;

            if (std::exchange(name, self) != self)
            {
                written.clear();
                months = {};
            }

            // A server outside a network has nobody to tell, the plan is its limit
            if (shared::ready() && !self.empty() && (!shared::over_main() || Clock::now() - told_main >= kMainPeriod))
            {
                told_main = Clock::now();

                auto &database = ansekai::db::thread_connection();
                bool others = has_others(database, self);
                bool everything = Clock::now() - rewritten >= kRewritePeriod;
                auto here = others ? tell(database, self, written, everything) : std::map<std::string, AccountBytes>{};
                auto learned = [&]
                {
                    if (others && learn(database, self, here))
                    {
                        shared_at = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                    }
                };

                // Before the main answers, and before the limits are looked at: it may be away while this server starts
                if (shared::over_main() && ansekai::usage::member_store::remember(database))
                {
                    learn(database, self, here);
                }

                if (everything)
                {
                    rewritten = Clock::now();
                }

                if (!shared::over_main())
                {
                    learned();
                }

                if (others && Clock::now() - months >= kMonthPeriod)
                {
                    tell_months(database, self);
                    months = Clock::now();
                }

                // Over the main the rows wait here until they go together, and what the others told comes back with them
                auto outcome = shared::over_main() ? ansekai::usage::member_store::round(database) : Outcome::Silent;

                if (outcome == Outcome::Heard)
                {
                    learned();
                }
                else if (outcome == Outcome::Alone)
                {
                    learn(database, self, here);
                }
            }

            if (!self.empty())
            {
                ansekai::usage::member_store::look_after(ansekai::db::thread_connection());
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "sharing usage failed: " << error.what() << std::endl;
        }

        // A server outside a network checks its limits too, with what it counts alone
        if (Clock::now() - limits_checked >= spend_every)
        {
            try
            {
                ansekai::usage::check_limits(ansekai::db::thread_connection());
            }
            catch (const std::exception &error)
            {
                std::cerr << "checking the overage limits failed: " << error.what() << std::endl;
            }

            limits_checked = Clock::now();
        }

        std::unique_lock lock(wait_mutex);
        // The limits are looked at in the same loop, so it goes round as often in between
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(kMainPeriod - (Clock::now() - told_main));

        wake.wait_for(lock, stop, shared::over_main() ? std::clamp<std::chrono::milliseconds>(left, std::chrono::milliseconds(100), kSharePeriod) : kSharePeriod, [] { return false; });
    }
}
