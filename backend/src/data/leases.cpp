#include "ansekai/data/leases.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/usage/usage.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <iostream>
#include <map>
#include <mutex>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::Transaction;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::seconds kLeaseLife(30);   // A member renews every few seconds, one that stopped loses its leases after this
constexpr std::chrono::seconds kSealedFor(120);  // Changes of a lease that was taken back are dropped for this long, the last trips were long done
constexpr std::chrono::seconds kHomeKeeps(1);
constexpr std::chrono::seconds kMemberWait(2); // A request of a player waits this long at most for the member that holds its data, a stuck member costs no more    // Data the home took back isn't lent again this soon, its code is likely not done with it

namespace
{
    struct Lease
    {
        std::string game;
        std::string player;
        std::string node;
        std::string token;
        Clock::time_point expires;
        std::map<std::string, uint64_t> written; // The last change written for each key, an older one that comes late is dropped
    };

    std::mutex mutex;
    std::map<std::string, Lease> active; // By game and player
    std::map<std::string, std::string> by_token;
    std::map<std::string, Clock::time_point> sealed; // Tokens taken back
    std::map<std::string, Clock::time_point> kept;   // Players the home took back lately, by game and player

    // Counts since the last report
    std::atomic<int64_t> granted{0};
    std::atomic<int64_t> taken_back{0};
    std::atomic<int64_t> taken_without_answer{0};
    std::atomic<int64_t> forwarded{0};
    std::atomic<int64_t> changes_written{0};

    thread_local bool writing_changes = false; // The changes of a lease are written now, the data functions must not ask for it back
    thread_local std::string caller;

    std::string key_of(const std::string &game, const std::string &player)
    {
        return game + "|" + player;
    }

    // The caller holds the mutex
    void seal(Database &database, std::map<std::string, Lease>::iterator lease)
    {
        kept[lease->first] = Clock::now() + kHomeKeeps;
        std::erase_if(kept, [now = Clock::now()](const auto &entry) { return entry.second < now; });
        sealed[lease->second.token] = Clock::now() + kSealedFor;
        by_token.erase(lease->second.token);
        database.query("DELETE FROM data_leases WHERE token = $1", {lease->second.token});
        active.erase(lease);

        std::erase_if(sealed, [now = Clock::now()](const auto &entry) { return entry.second < now; });
    }

    // Inside a transaction the data stays here until it ends: a lease waits for the same row, so no member takes the data
    // between a read of the code here and the write it makes from it
    void hold_player(Database &database, const std::string &player_id)
    {
        if (database.transaction_depth > 0)
        {
            database.query("SELECT 1 FROM players WHERE id = $1 FOR UPDATE", {ansekai::db::id(player_id)});
        }
    }

    class WritingChanges
    {
    public:
        WritingChanges() : before_(writing_changes)
        {
            writing_changes = true;
        }

        ~WritingChanges()
        {
            writing_changes = before_;
        }

        WritingChanges(const WritingChanges &) = delete;
        WritingChanges &operator=(const WritingChanges &) = delete;

    private:
        bool before_;
    };
} // namespace

/**
 * Before the home touches the data of a player
 */
void ansekai::data::leases::before_access(Database &database, const std::string &game_id, const std::string &player_id, bool write)
{
    if (writing_changes)
    {
        return;
    }

    // A read alone takes what the home has: the member sends its changes every few milliseconds, a call to it would hold a thread here for a trip
    bool take_back = write || database.transaction_depth > 0;

    if (!take_back)
    {
        return;
    }

    std::string key = key_of(game_id, player_id);
    std::string node;
    std::string token;

    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);

        if (lease == active.end())
        {
            return;
        }

        if (lease->second.expires < Clock::now())
        {
            seal(database, lease);
            return;
        }

        // A call of the member itself was made before it held the data, its trip brought it before the lease: the lease stays
        if (lease->second.node == caller)
        {
            return;
        }

        node = lease->second.node;
        token = lease->second.token;
    }

    // The member sends what it didn't send yet to the home on a trip of its own and answers after the home wrote it
    // No lock is held here: that trip writes the rows of the player on another thread
    auto answer = ansekai::rooms::network::call(node, "/api/network/data/take", {{"game", game_id}, {"player", player_id}, {"token", token}, {"release", true}}, kMemberWait);

    if (!answer)
    {
        std::cerr << "the server " << node << " didn't give back the data of a player, its last changes may be lost" << std::endl;
        taken_without_answer++;
    }
    else
    {
        taken_back++;
    }

    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);

        if (lease != active.end() && lease->second.token == token)
        {
            seal(database, lease);
        }
    }

    hold_player(database, player_id);
}

/**
 * Send a write of the home to the member that holds the data
 */
std::optional<json> ansekai::data::leases::forward(Database &database, const std::string &game_id, const std::string &player_id, const std::string &name,
                                                   const json &arguments)
{
    // A transaction may read and write more after this, the data comes back for it instead
    if (writing_changes || database.transaction_depth > 0)
    {
        return std::nullopt;
    }

    std::string node;
    std::string token;

    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key_of(game_id, player_id));

        if (lease == active.end() || lease->second.expires < Clock::now() || lease->second.node == caller)
        {
            return std::nullopt;
        }

        node = lease->second.node;
        token = lease->second.token;
    }

    auto answer = ansekai::rooms::network::call(node, "/api/network/data/apply", {{"game", game_id}, {"player", player_id}, {"token", token}, {"name", name}, {"arguments", arguments}},
                                                kMemberWait);

    // A member that didn't answer at all won't give the data back either: the home takes it now, the changes it didn't send are lost
    if (!answer && answer.error().status == 0)
    {
        std::cerr << "the server " << node << " didn't answer for the data of a player, the home takes it back without its last changes" << std::endl;
        taken_without_answer++;

        std::scoped_lock lock(mutex);
        auto lease = active.find(key_of(game_id, player_id));

        if (lease != active.end() && lease->second.token == token)
        {
            seal(database, lease);
        }

        return std::nullopt;
    }

    if (!answer || !answer->contains("answer"))
    {
        return std::nullopt;
    }

    forwarded++;

    return *answer;
}

/**
 * Lend the data of a player to a member
 */
std::optional<json> ansekai::data::leases::grant(Database &database, const std::string &game_id, const std::string &player_id, const std::string &member)
{
    if (database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {ansekai::db::id(player_id), ansekai::db::id(game_id)}).empty())
    {
        return std::nullopt;
    }

    std::string key = key_of(game_id, player_id);

    // Another member has it: it comes back here first, with what that member didn't send yet; outside the transaction below,
    // that member writes its changes on another thread
    bool other = false;

    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);
        auto home = kept.find(key);

        // The home is likely still at it, the member reaches the data over the network for now
        if (home != kept.end() && home->second > Clock::now())
        {
            return std::nullopt;
        }

        other = lease != active.end() && lease->second.node != member && lease->second.expires >= Clock::now();
    }

    if (other)
    {
        before_access(database, game_id, player_id, true);
    }

    // Code of the home that is in the middle of a transaction on this player holds the row, the lease waits for it to end
    Transaction transaction(database);

    database.query("SELECT 1 FROM players WHERE id = $1 FOR UPDATE", {ansekai::db::id(player_id)});

    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);

        // The member has it already: the same lease, longer
        if (lease != active.end() && lease->second.node == member && lease->second.expires >= Clock::now())
        {
            lease->second.expires = Clock::now() + kLeaseLife;
            database.query("UPDATE data_leases SET expires_at = now() + $2 * interval '1 second' WHERE token = $1",
                           {lease->second.token, std::to_string(kLeaseLife.count())});

            json entries = json::array();
            WritingChanges reading;

            for (const auto &entry : ansekai::data::list_entries(database, game_id, player_id))
            {
                entries.push_back({{"key", entry.key}, {"value", json::parse(entry.value)}, {"version", entry.version}});
            }

            transaction.commit();

            return json{{"token", lease->second.token}, {"entries", entries}};
        }
    }

    // Another member took it while this one waited for the row, it asks again later
    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);

        if (lease != active.end() && lease->second.node != member && lease->second.expires >= Clock::now())
        {
            return std::nullopt;
        }
    }

    std::string token = ansekai::auth::random_token(16);
    json entries = json::array();

    // What the account may still save, the member keeps the writes it holds under it; other servers write meanwhile, so it is a guess
    auto owner = database.query("SELECT u.id, u.plan FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {ansekai::db::id(game_id)});
    int64_t space = owner.empty() ? 0
                                  : std::max<int64_t>(ansekai::usage::account_limit(database, *owner.front()[0], *owner.front()[1]) -
                                                          ansekai::usage::account_totals(database, *owner.front()[0]).total(),
                                                      0);

    {
        WritingChanges reading;

        for (const auto &entry : ansekai::data::list_entries(database, game_id, player_id))
        {
            entries.push_back({{"key", entry.key}, {"value", json::parse(entry.value)}, {"version", entry.version}});
        }
    }

    std::scoped_lock lock(mutex);

    database.query("INSERT INTO data_leases (game_id, player_id, node, token, expires_at) VALUES ($1, $2, $3, $4, now() + $5 * interval '1 second') "
                   "ON CONFLICT (game_id, player_id) DO UPDATE SET node = EXCLUDED.node, token = EXCLUDED.token, expires_at = EXCLUDED.expires_at",
                   {game_id, player_id, member, token, std::to_string(kLeaseLife.count())});

    if (auto old = active.find(key); old != active.end())
    {
        by_token.erase(old->second.token);
        active.erase(old);
    }

    active[key] = Lease{game_id, player_id, member, token, Clock::now() + kLeaseLife, {}};
    by_token[token] = key;
    transaction.commit();
    granted++;

    return json{{"token", token}, {"entries", entries}, {"space", space}};
}

/**
 * Renew and give up leases of a member
 */
json ansekai::data::leases::renew(Database &database, const std::string &member, const json &keep, const json &release)
{
    json kept = json::array();
    std::scoped_lock lock(mutex);

    for (const json &token : release.is_array() ? release : json::array())
    {
        auto found = token.is_string() ? by_token.find(token.get<std::string>()) : by_token.end();

        if (found != by_token.end())
        {
            auto lease = active.find(found->second);

            if (lease != active.end() && lease->second.node == member)
            {
                seal(database, lease);
            }
        }
    }

    for (const json &token : keep.is_array() ? keep : json::array())
    {
        auto found = token.is_string() ? by_token.find(token.get<std::string>()) : by_token.end();

        if (found == by_token.end())
        {
            continue;
        }

        auto lease = active.find(found->second);

        if (lease != active.end() && lease->second.node == member && lease->second.expires >= Clock::now())
        {
            lease->second.expires = Clock::now() + kLeaseLife;
            database.query("UPDATE data_leases SET expires_at = now() + $2 * interval '1 second' WHERE token = $1", {lease->second.token, std::to_string(kLeaseLife.count())});
            kept.push_back(lease->second.token);
        }
    }

    return kept;
}

/**
 * Write the changes of a member
 */
json ansekai::data::leases::write_changes(Database &database, const std::string &member, const std::string &game_id, const json &changes)
{
    json failed = json::array();

    for (const json &change : changes.is_array() ? changes : json::array())
    {
        std::string token = change.value("token", "");
        std::string key = change.value("key", "");
        uint64_t number = change.value("seq", uint64_t(0));
        std::string game;
        std::string player;

        {
            std::scoped_lock lock(mutex);
            auto found = by_token.find(token);

            // Taken back since: the home wrote after it, this change is older than that
            if (found == by_token.end())
            {
                if (!sealed.contains(token))
                {
                    failed.push_back({{"key", key}, {"error", "the lease is gone"}});
                }

                continue;
            }

            Lease &lease = active.at(found->second);

            // Only a lease of the game of this trip that still holds: an old lease of another game the member once ran opens nothing through it
            if (lease.node != member || lease.game != game_id || lease.expires < Clock::now() || number <= lease.written[key])
            {
                continue;
            }

            lease.written[key] = number;
            game = lease.game;
            player = lease.player;
        }

        changes_written++;

        WritingChanges writing;

        try
        {
            if (change.value("op", "") == "delete")
            {
                ansekai::data::delete_entry(database, game, player, key, std::nullopt);
                continue;
            }

            ansekai::data::Entry entry;
            auto result = ansekai::data::set_entry(database, game, player, key, change.contains("value") ? change["value"].dump() : "null", std::nullopt, entry);

            if (result != ansekai::data::Write::Done)
            {
                failed.push_back({{"game", game}, {"key", key}, {"error", result == ansekai::data::Write::StorageFull ? "storage_full" : "too_many_keys"}});
            }
        }
        catch (const std::exception &error)
        {
            failed.push_back({{"game", game}, {"key", key}, {"error", error.what()}});
        }
    }

    return failed;
}

/**
 * The member of the request of this thread
 */
void ansekai::data::leases::set_caller(std::string member)
{
    caller = std::move(member);
}

/**
 * Load the leases at start
 */
void ansekai::data::leases::load(Database &database)
{
    std::scoped_lock lock(mutex);

    for (const auto &row : database.query("SELECT game_id, player_id, node, token, extract(epoch FROM expires_at - now())::bigint FROM data_leases WHERE expires_at > now()"))
    {
        std::string key = key_of(*row[0], *row[1]);

        active[key] = Lease{*row[0], *row[1], *row[2], *row[3], Clock::now() + std::chrono::seconds(std::stoll(*row[4])), {}};
        by_token[*row[3]] = key;
    }
}

/**
 * What the leases did since the last report
 */
std::string ansekai::data::leases::report()
{
    std::size_t leases = 0;

    {
        std::scoped_lock lock(mutex);
        leases = active.size();
    }

    int64_t given = granted.exchange(0);
    int64_t back = taken_back.exchange(0);
    int64_t lost = taken_without_answer.exchange(0);
    int64_t sent = forwarded.exchange(0);
    int64_t written = changes_written.exchange(0);

    if (lost > 0)
    {
        ansekai::site::alerts::tell("Data of players was taken back without its last changes",
                                    std::to_string(lost) + " players held by servers that didn't answer, the changes of their last moments are lost");
    }

    if (leases == 0 && given + back + lost + sent + written == 0)
    {
        return "";
    }

    return std::format("data of players lent to rooms on other servers: {} now, {} lent, {} taken back, {} taken back without an answer, {} writes sent to rooms, {} changes written",
                       leases, given, back, lost, sent, written);
}
