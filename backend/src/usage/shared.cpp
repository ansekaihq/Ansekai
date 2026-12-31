#include "ansekai/usage/shared.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/member_store.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

/**
 * Usings
 */
using ansekai::usage::shared::Heard;
using ansekai::usage::shared::Row;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::chrono::seconds kKeysFor(10);     // The members change rarely, their keys are read again after this
constexpr std::size_t kAccountsPerQuery = 100;
constexpr std::size_t kMaxChecked = 200000;      // Rows whose signature was checked, they come again every few seconds
constexpr std::size_t kMaxNewest = 200000;
constexpr int kSignedFormat = 3;                 // Members of this format sign their rows
constexpr int64_t kClockAhead = 5 * 60 * 1000;   // Milliseconds a row may be from the future, one with a wrong clock would hide every later one

namespace
{
    // The key of a member that is out, and the month it left in as YYYY-MM
    struct Gone
    {
        std::string key;
        std::string month;
    };

    // Who may tell something: the members, and those that are out for the months they were here
    struct Members
    {
        std::map<std::string, std::string> keys;
        std::map<std::string, int64_t> joined;
        std::map<std::string, std::vector<Gone>> gone; // Of those the admin took out or forgot, a name may have had more than one
        std::set<std::string, std::less<>> before;
        std::set<std::string> known; // Whose build gossip told
        Clock::time_point read{};
    };

    std::mutex mutex;
    std::shared_ptr<const Members> known;
    std::unordered_set<std::string> checked;
    std::unordered_map<std::string, std::pair<int64_t, json>> newest; // The latest row of each server and key for an account, an older one put back in its place says nothing

    std::shared_ptr<const Members> members()
    {
        {
            std::scoped_lock lock(mutex);

            if (known && Clock::now() - known->read < kKeysFor)
            {
                return known;
            }
        }

        auto read = std::make_shared<Members>();
        auto &database = ansekai::db::thread_connection();
        auto health = ansekai::network::gossip::health();

        for (const auto &row : database.query("SELECT name, certificate, (extract(epoch FROM joined_at) * 1000)::bigint FROM network_members"))
        {
            read->keys[*row[0]] = ansekai::network::certificate_key(ansekai::core::parse_json(*row[1]));
            read->joined[*row[0]] = std::stoll(*row[2]);

            if (auto found = health.find(*row[0]); found != health.end() && found->second.newest != 0)
            {
                read->known.insert(*row[0]);

                if (found->second.newest < kSignedFormat)
                {
                    read->before.insert(*row[0]);
                }
            }
        }

        std::set<std::string> present;

        for (const auto &[name, key] : read->keys)
        {
            present.insert(key);
        }

        for (const auto &row : database.query("SELECT name, member_key, to_char(removed_at AT TIME ZONE 'UTC', 'YYYY-MM') FROM network_removed WHERE member_key <> '' "
                                              "UNION SELECT name, member_key, to_char(forgotten_at AT TIME ZONE 'UTC', 'YYYY-MM') FROM network_forgotten"))
        {
            // The key of a member that is here: that server has another name now and tells its months under that one, they don't count twice
            if (!present.contains(*row[1]))
            {
                read->gone[*row[0]].push_back({*row[1], *row[2]});
            }
        }

        read->read = Clock::now();

        std::scoped_lock lock(mutex);

        known = read;

        return read;
    }

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // The numbers of a row, empty when its server didn't write it
    std::optional<Row> read_row(const Members &all, const std::string &network, const std::string &account, const std::string &kind, const std::string &node, const std::string &body,
                                 const std::string &signature)
    {
        std::vector<std::string> keys;

        if (auto key = all.keys.find(node); key != all.keys.end() && !key->second.empty())
        {
            keys.push_back(key->second);
        }

        // The months a server was here stay on the bill after it left, up to the one it left in. What it keeps doesn't count anymore, nobody reaches it there
        if (auto old = all.gone.find(node); old != all.gone.end() && kind != ansekai::usage::shared::kSaves)
        {
            for (const Gone &one : old->second)
            {
                if (kind <= one.month)
                {
                    keys.push_back(one.key);
                }
            }
        }

        std::string text = ansekai::usage::member_store::signed_text(network, account, kind, node, body);
        std::string name = account + " " + kind + " " + node + " ";
        std::string present = all.keys.contains(node) ? all.keys.at(node) : "";
        int64_t joined = all.joined.contains(node) ? all.joined.at(node) : 0;
        std::string signer;
        std::string mark;

        for (const std::string &key : keys)
        {
            std::string found = ansekai::auth::sha256_hex(key + signature + text);
            bool good = false;

            {
                std::scoped_lock lock(mutex);

                good = checked.contains(found);
            }

            if (good || ansekai::auth::verify_signature(key, text, signature))
            {
                mark = std::move(found);
                signer = key;
                break;
            }
        }

        if (mark.empty())
        {
            return std::nullopt;
        }

        json numbers = ansekai::core::parse_json(body);

        if (!numbers.is_object() || !numbers.contains("at") || !numbers["at"].is_number_integer())
        {
            return std::nullopt;
        }

        int64_t at = numbers["at"].get<int64_t>();

        if (at > now_ms() + kClockAhead)
        {
            return std::nullopt;
        }

        std::scoped_lock lock(mutex);

        if (checked.size() >= kMaxChecked)
        {
            checked.clear();
        }

        if (newest.size() >= kMaxNewest)
        {
            newest.clear();
        }

        checked.insert(std::move(mark));

        // A server that came back under its name wrote over what it told before, the old row put back says nothing either
        if (signer != present)
        {
            if (auto now = newest.find(name + present); now != newest.end())
            {
                return Row{now->second.second, false, joined};
            }
        }

        auto &last = newest[name + signer];

        if (at >= last.first)
        {
            last = {at, numbers};
        }

        return Row{last.second, signer != present, joined};
    }
} // namespace

/**
 * Tell what this server counted
 */
bool ansekai::usage::shared::tell(const std::string &account, const std::string &kind, json numbers)
{
    auto settings = ansekai::site::settings();

    if (ansekai::usage::member_store::used())
    {
        ansekai::usage::member_store::tell(account, kind, std::move(numbers));
        return true;
    }

    if (settings->node_name.empty() || settings->member_private.empty())
    {
        return true;
    }

    numbers["at"] = now_ms();

    std::string body = numbers.dump();
    std::string signature = ansekai::auth::sign(settings->member_private, ansekai::usage::member_store::signed_text(settings->network_id, account, kind, settings->node_name, body));

    return ansekai::scylla::query("INSERT INTO signed_usage (account, kind, node, body, signature) VALUES (?, ?, ?, ?, ?)",
                                  {ansekai::scylla::Uuid{account}, kind, settings->node_name, body, signature})
        .has_value();
}

/**
 * Is there a way to the others
 */
bool ansekai::usage::shared::over_main()
{
    return ansekai::usage::member_store::used();
}

bool ansekai::usage::shared::shares()
{
    return over_main() || ansekai::scylla::enabled();
}

bool ansekai::usage::shared::ready()
{
    return over_main() || ansekai::scylla::connected();
}

/**
 * What the others told
 */
std::optional<std::map<std::string, Heard>> ansekai::usage::shared::heard(const std::vector<std::string> &accounts, const std::string &kind, bool for_bill)
{
    auto settings = ansekai::site::settings();
    auto all = members();
    std::map<std::string, Heard> found;

    if (over_main())
    {
        for (const auto &row : ansekai::usage::member_store::rows_of(ansekai::db::thread_connection(), accounts, kind, for_bill))
        {
            if (auto told = read_row(*all, settings->network_id, row.account, kind, row.server, row.body, row.signature))
            {
                // Whether something was used after payments started goes by the clock of the main, a server that is ahead counted nothing after its row came
                if (row.taken_at != 0)
                {
                    told->numbers["at"] = std::min(told->numbers["at"].get<int64_t>(), row.taken_at);
                }

                if (row.most)
                {
                    told->numbers.update(ansekai::usage::use_json(ansekai::usage::use_from(told->numbers).most(*row.most)));
                }

                told->at_most = row.at_most;
                found[row.account][row.server] = std::move(*told);
            }
        }

        return found;
    }

    for (std::size_t start = 0; start < accounts.size(); start += kAccountsPerQuery)
    {
        std::string marks;
        std::vector<ansekai::scylla::Value> values;

        for (std::size_t index = start; index < std::min(accounts.size(), start + kAccountsPerQuery); index++)
        {
            marks += marks.empty() ? "?" : ", ?";
            values.push_back(ansekai::scylla::Uuid{accounts[index]});
        }

        values.push_back(kind);

        auto rows = ansekai::scylla::query("SELECT account, node, body, signature FROM signed_usage WHERE account IN (" + marks + ") AND kind = ?", values);

        if (!rows)
        {
            return std::nullopt;
        }

        for (const auto &row : *rows)
        {
            const std::string node = row[1].value_or("");

            if (node == settings->node_name)
            {
                continue;
            }

            if (auto told = read_row(*all, settings->network_id, *row[0], kind, node, row[2].value_or(""), row[3].value_or("")))
            {
                found[*row[0]][node] = std::move(*told);
            }
        }
    }

    return found;
}

/**
 * Does a member run a build from before
 */
bool ansekai::usage::shared::from_before(const std::string &member)
{
    return members()->before.contains(member);
}

bool ansekai::usage::shared::from_before(const std::string &member, double at)
{
    auto all = members();
    auto joined = all->joined.find(member);

    return all->before.contains(member) && joined != all->joined.end() && at >= static_cast<double>(joined->second);
}

bool ansekai::usage::shared::any_before()
{
    return !members()->before.empty();
}

std::set<std::string> ansekai::usage::shared::known_builds()
{
    return members()->known;
}

/**
 * A number of a row
 */
double ansekai::usage::shared::number(const json &numbers, const char *name)
{
    auto field = numbers.find(name);
    double value = field != numbers.end() && field->is_number() ? field->get<double>() : 0;

    return std::isfinite(value) ? std::max(value, 0.0) : 0;
}

double ansekai::usage::shared::number(const std::optional<std::string> &column)
{
    try
    {
        return column ? static_cast<double>(std::max(std::stoll(*column), 0ll)) : 0;
    }
    catch (const std::exception &)
    {
        return 0;
    }
}
