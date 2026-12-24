#include "ansekai/data/leases.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/usage/usage.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <expected>
#include <format>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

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
constexpr std::chrono::seconds kLeaseLife(30);  // A member renews every few seconds
constexpr std::chrono::hours kStaleLife(1);      // One that didn't may still hold changes: its lease stays until somebody else needs the data, or until this
constexpr std::chrono::seconds kSealedFor(120);  // Changes of a lease that was taken back are left out for this long, the last trips were long done
constexpr std::chrono::seconds kHomeKeeps(1);    // Data the home took back isn't lent again this soon, its code is likely not done with it
constexpr std::chrono::seconds kMemberWait(2);   // A request of a player waits this long at most for the member that holds its data
constexpr std::chrono::seconds kChangesWait(5);  // The changes of a trip wait this long in all for runs that hold their players, the member waits ten
constexpr std::chrono::milliseconds kChangeRetry(5);
constexpr const char *kDeadlock = "40P01";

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
    // A lease that was taken back, with what the home had written of it. Changes of it may still come: one it wrote comes once more with the next trip,
    // and one to a key that is as it was when the lease ended is written like before. Only a key the home wrote itself keeps the value of the home
    struct Sealed
    {
        Clock::time_point until;
        std::string game;
        std::string player;
        std::string node;
        std::map<std::string, uint64_t> written;
        std::map<std::string, std::string> marks; // Of the keys of the player at the end of the lease
    };

    std::map<std::string, Sealed> sealed;
    Clock::time_point loaded_at; // Leases taken back before this start aren't known, a change of one may just come for the second time
    std::map<std::string, Clock::time_point> kept;   // Players the home took back lately, by game and player

    // Counts since the last report
    std::atomic<int64_t> granted{0};
    std::atomic<int64_t> taken_back{0};
    std::atomic<int64_t> taken_without_answer{0};
    std::atomic<int64_t> forwarded{0};
    std::atomic<int64_t> changes_written{0};
    std::atomic<int64_t> changes_lost{0};

    thread_local bool writing_changes = false; // The changes of a lease are written now, the data functions must not ask for it back
    thread_local std::string caller;

    std::string key_of(const std::string &game, const std::string &player)
    {
        return game + "|" + player;
    }

    // What tells a value from a later one of the same key, also when it was deleted and made again
#define ANSEKAI_ENTRY_MARK "version || ' ' || updated_at"

    using Marks = std::map<std::string, std::string>;

    Marks marks_of(Database &database, const std::string &game, const std::string &player)
    {
        Marks marks;

        for (const auto &row : database.query("SELECT key, " ANSEKAI_ENTRY_MARK " FROM player_data WHERE game_id = $1 AND player_id = $2", {game, player}))
        {
            marks[*row[0]] = *row[1];
        }

        return marks;
    }

    // The caller holds the mutex
    void seal(Database &database, std::map<std::string, Lease>::iterator lease, Marks marks)
    {
        database.query("DELETE FROM data_leases WHERE token = $1", {lease->second.token});
        kept[lease->first] = Clock::now() + kHomeKeeps;
        std::erase_if(kept, [now = Clock::now()](const auto &entry) { return entry.second < now; });
        std::erase_if(sealed, [now = Clock::now()](const auto &entry) { return entry.second.until < now; });
        sealed[lease->second.token] = {Clock::now() + kSealedFor, lease->second.game, lease->second.player, lease->second.node, std::move(lease->second.written), std::move(marks)};
        by_token.erase(lease->second.token);
        active.erase(lease);
    }

    void seal(Database &database, std::map<std::string, Lease>::iterator lease)
    {
        seal(database, lease, marks_of(database, lease->second.game, lease->second.player));
    }

    // Ask a member for the data of a player. One that gossip knows as dead isn't asked for each of its players again. A slow one is: it may still
    // hold changes, and it can be slow just because the run that asks holds rows its changes wait for
    std::expected<json, ansekai::rooms::network::Failure> ask(const std::string &node, std::string_view path, const json &body)
    {
        auto health = ansekai::network::gossip::health();

        if (auto found = health.find(node); found != health.end() && found->second.status == "dead")
        {
            return std::unexpected(ansekai::rooms::network::Failure{0, nullptr});
        }

        return ansekai::rooms::network::call(node, path, body, kMemberWait);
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

namespace
{
    // One change of a member on its way into the database
    struct Change
    {
        std::string token;
        std::string key;
        uint64_t number = 0;
        std::optional<std::string> value; // Empty deletes the key
        std::string game;
        std::string player;
    };

    enum class Outcome
    {
        Written,
        Known,   // It was written before
        Waits,   // Somebody else holds the player or the numbers of the game
        Closed,  // The home took the data back
        Missing, // The player is gone
        Full,
        TooManyKeys
    };

    // A change as a member sends it, empty when it is none. Fields of another type count as missing
    std::optional<Change> read_change(const json &entry, const std::string &game)
    {
        if (!entry.is_object())
        {
            return std::nullopt;
        }

        auto text = [&entry](const char *name)
        {
            auto field = entry.find(name);

            return field != entry.end() && field->is_string() ? field->get<std::string>() : std::string();
        };
        auto seq = entry.find("seq");
        Change change;

        change.token = text("token");
        change.key = text("key");
        change.number = seq != entry.end() && seq->is_number_unsigned() ? seq->get<uint64_t>() : 0;
        change.game = game;

        if (text("op") != "delete")
        {
            change.value = entry.contains("value") ? entry["value"].dump(-1, ' ', false, json::error_handler_t::replace) : "null";
        }

        return change;
    }

    // Write the value, whoever calls it holds the rows
    Outcome apply(Database &database, const Change &change)
    {
        WritingChanges writing;

        if (!change.value)
        {
            ansekai::data::delete_entry(database, change.game, change.player, change.key, std::nullopt);

            return Outcome::Written;
        }

        ansekai::data::Entry entry;
        auto result = ansekai::data::set_entry(database, change.game, change.player, change.key, *change.value, std::nullopt, entry);

        return result == ansekai::data::Write::Done ? Outcome::Written : result == ansekai::data::Write::StorageFull ? Outcome::Full : Outcome::TooManyKeys;
    }

    // Empty without the key
    std::string mark_of(Database &database, const Change &change)
    {
        auto rows = database.query("SELECT " ANSEKAI_ENTRY_MARK " FROM player_data WHERE game_id = $1 AND player_id = $2 AND key = $3", {change.game, change.player, change.key});

        return rows.empty() ? "" : *rows.front()[0];
    }

    // What was written last for a key, wherever its lease is by now; the caller holds the mutex
    uint64_t *written_of(const std::string &token, const std::string &key)
    {
        if (auto found = by_token.find(token); found != by_token.end())
        {
            return &active.at(found->second).written[key];
        }

        auto seal = sealed.find(token);

        return seal != sealed.end() ? &seal->second.written[key] : nullptr;
    }

    // The home takes the data back: the last changes of the member are written and the lease ends, all in the transaction of the caller. They come once
    // more with the next trip of the member. Once this is saved they are known then; when it was undone they are written like any late change
    void take_over(Database &database, const std::string &lease_key, const std::string &token, const json &changes)
    {
        std::string game;
        std::string player;
        std::map<std::string, uint64_t> written;

        {
            std::scoped_lock lock(mutex);
            auto lease = active.find(lease_key);

            // Another thread was quicker
            if (lease == active.end() || lease->second.token != token)
            {
                return;
            }

            game = lease->second.game;
            player = lease->second.player;
            written = lease->second.written;
        }

        Marks before = marks_of(database, game, player);
        std::map<std::string, uint64_t> now;

        for (const json &entry : changes.is_array() ? changes : json::array())
        {
            auto read = read_change(entry, game);

            if (!read || read->token != token || read->number <= written[read->key])
            {
                continue;
            }

            read->player = player;

            // One that doesn't fit is left to the trip, the log of the room names it there
            if (apply(database, *read) == Outcome::Written)
            {
                written[read->key] = now[read->key] = read->number;
            }
        }

        Marks after = now.empty() ? Marks() : marks_of(database, game, player);

        ansekai::realtime::after_commit([token, now, after]
        {
            std::scoped_lock lock(mutex);

            auto seal = sealed.find(token);

            for (const auto &[key, number] : seal != sealed.end() ? now : std::map<std::string, uint64_t>())
            {
                auto mark = after.find(key);

                seal->second.written[key] = std::max(seal->second.written[key], number);
                seal->second.marks[key] = mark != after.end() ? mark->second : "";
            }
        });

        std::scoped_lock lock(mutex);

        if (auto lease = active.find(lease_key); lease != active.end() && lease->second.token == token)
        {
            seal(database, lease, std::move(before));
        }
    }

    // Write a change when nobody is in its way. It never waits while it holds something: a run of the home that has the numbers of the game may be about
    // to take the data of this player, each would wait for the other.
    // A change that found somebody there stands in line for the numbers of the game with its next try, holding nothing: every write of the game does,
    // and one that only looks whether they are free would never get them in a busy game
    Outcome write_change(Database &database, const Change &change, std::optional<std::chrono::milliseconds> in_line)
    {
        Transaction transaction(database, {.lock = in_line.value_or(std::chrono::milliseconds(0))});
        ansekai::realtime::HeldChanges held;

        if (in_line)
        {
            database.query("SELECT 1 FROM game_storage WHERE game_id = $1 FOR UPDATE", {change.game});
        }

        auto free = database.query("SELECT (SELECT 1 FROM players WHERE id = $1 FOR UPDATE SKIP LOCKED) IS NOT NULL, EXISTS (SELECT 1 FROM players WHERE id = $1), "
                                   "(SELECT 1 FROM game_storage WHERE game_id = $2 FOR UPDATE SKIP LOCKED) IS NOT NULL OR NOT EXISTS (SELECT 1 FROM game_storage WHERE game_id = $2)",
                                   {change.player, change.game})
                        .front();

        if (*free[1] != "t")
        {
            return Outcome::Missing;
        }

        if (*free[0] != "t" || *free[2] != "t")
        {
            return Outcome::Waits;
        }

        bool open = false;
        bool lent = false;
        std::string mark; // Of the key when the lease ended
        uint64_t before = 0;

        {
            std::scoped_lock lock(mutex);

            open = by_token.contains(change.token);
            lent = active.contains(key_of(change.game, change.player));

            if (auto seal = sealed.find(change.token); seal != sealed.end())
            {
                auto known = seal->second.marks.find(change.key);

                mark = known != seal->second.marks.end() ? known->second : "";
            }

            uint64_t *written = written_of(change.token, change.key);

            if (written != nullptr && change.number <= *written)
            {
                return Outcome::Known;
            }

            if (written == nullptr)
            {
                return Outcome::Closed;
            }
        }

        // The home took the data back. What it wrote is newer, a key it left alone still takes the change; not when somebody holds the data again
        if (!open && (lent || mark_of(database, change) != mark))
        {
            return Outcome::Closed;
        }

        {
            std::scoped_lock lock(mutex);

            if (uint64_t *written = written_of(change.token, change.key))
            {
                before = std::exchange(*written, change.number);
            }
        }

        try
        {
            Outcome outcome = apply(database, change);

            mark = mark_of(database, change);
            transaction.commit();
            held.release();

            // The next late change of the key goes on from this one
            std::scoped_lock lock(mutex);

            if (auto seal = sealed.find(change.token); seal != sealed.end())
            {
                seal->second.marks[change.key] = mark;
            }

            return outcome;
        }
        catch (const std::exception &)
        {
            // It isn't written, the next try or the next trip brings it
            std::scoped_lock lock(mutex);

            if (uint64_t *written = written_of(change.token, change.key); written != nullptr && *written == change.number)
            {
                *written = before;
            }

            throw;
        }
    }
} // namespace

/**
 * Before the home touches the data of a player
 */
void ansekai::data::leases::before_access(Database &database, const std::string &game, const std::string &player, bool write)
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

    std::string game_id = ansekai::db::id(game);
    std::string player_id = ansekai::db::id(player);
    std::string key = key_of(game_id, player_id);
    std::string node;
    std::string token;

    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);

        // A call of the member itself was made before it held the data, its trip brought it before the lease: the lease stays
        if (lease == active.end() || lease->second.node == caller)
        {
            return;
        }

        node = lease->second.node;
        token = lease->second.token;
    }

    // The answer brings what the member didn't send yet: a run that writes several players holds the numbers of the game by now, on another thread those
    // changes would wait for it and it for them. A member from before this sends them on a trip of its own and answers after it
    // One whose lease ran out is asked too, it couldn't renew while this server or the network was away and went on with its rooms
    auto answer = ask(node, "/api/network/data/take", {{"game", game_id}, {"player", player_id}, {"token", token}, {"release", true}, {"inline", true}});

    if (!answer)
    {
        std::cerr << "the server " << node << " didn't give back the data of a player, its last changes may be lost" << std::endl;
        taken_without_answer++;
    }
    else
    {
        taken_back++;
    }

    // A single write has no transaction yet, the data changes hands in one. Inside of one it stays here until the end: a lease waits for the row of the
    // player, so no member takes the data between a read of the code here and the write it makes from it
    std::optional<Transaction> own;
    std::optional<ansekai::realtime::HeldChanges> held;

    if (database.transaction_depth == 0)
    {
        own.emplace(database);
        held.emplace();
    }

    ansekai::data::line_up(database, game_id, player_id);
    take_over(database, key, token, answer ? answer->value("changes", json::array()) : json::array());

    if (own)
    {
        own->commit();
        held->release();
    }
}

/**
 * Send a write of the home to the member that holds the data
 */
std::optional<json> ansekai::data::leases::forward(Database &database, const std::string &game, const std::string &player, const std::string &name,
                                                   const json &arguments)
{
    // A transaction may read and write more after this, the data comes back for it instead
    if (writing_changes || database.transaction_depth > 0)
    {
        return std::nullopt;
    }

    std::string game_id = ansekai::db::id(game);
    std::string player_id = ansekai::db::id(player);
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

    auto answer = ask(node, "/api/network/data/apply", {{"game", game_id}, {"player", player_id}, {"token", token}, {"name", name}, {"arguments", arguments}});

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

    if (!answer || !answer->contains("answer") || !(*answer)["answer"].is_object())
    {
        return std::nullopt;
    }

    forwarded++;

    return *answer;
}

/**
 * Lend the data of a player to a member
 */
std::optional<json> ansekai::data::leases::grant(Database &database, const std::string &game, const std::string &player, const std::string &member)
{
    // The same player under one name, whatever letters the id came in
    std::string game_id = ansekai::db::id(game);
    std::string player_id = ansekai::db::id(player);

    if (database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player_id, game_id}).empty())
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

        other = lease != active.end() && lease->second.node != member;
    }

    if (other)
    {
        before_access(database, game_id, player_id, true);
    }

    // Code of the home that is in the middle of a transaction on this player holds the row, the lease waits for it to end
    Transaction transaction(database);

    database.query("SELECT 1 FROM players WHERE id = $1 FOR UPDATE", {player_id});

    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);

        // The member has it already: the same lease, longer. One that started again counts its changes on from the last one written here,
        // from one on they would look like changes that came before. After a lease ran out the member gets a new one, a build from before this
        // starts to count from one whatever it is told
        if (lease != active.end() && lease->second.node == member && lease->second.expires >= Clock::now())
        {
            lease->second.expires = Clock::now() + kLeaseLife;
            database.query("UPDATE data_leases SET expires_at = now() + $2 * interval '1 second' WHERE token = $1",
                           {lease->second.token, std::to_string(kLeaseLife.count())});

            json entries = json::array();
            WritingChanges reading;

            for (const auto &entry : ansekai::data::list_entries(database, game_id, player_id))
            {
                entries.push_back({{"key", entry.key}, {"value", ansekai::core::stored_json(entry.value)}, {"version", entry.version}});
            }

            transaction.commit();

            uint64_t newest = 0;

            for (const auto &[key_written, number] : lease->second.written)
            {
                newest = std::max(newest, number);
            }

            return json{{"token", lease->second.token}, {"entries", entries}, {"seq", newest}};
        }
    }

    // Another member took it while this one waited for the row, it asks again later
    {
        std::scoped_lock lock(mutex);
        auto lease = active.find(key);

        if (lease != active.end() && lease->second.node != member)
        {
            return std::nullopt;
        }
    }

    std::string token = ansekai::auth::random_token(16);
    json entries = json::array();

    // What the account may still save, the member keeps the writes it holds under it; other servers write meanwhile, so it is a guess
    auto owner = database.query("SELECT u.id, u.plan FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id});
    int64_t space = owner.empty() ? 0
                                  : std::max<int64_t>(ansekai::usage::account_limit(database, *owner.front()[0], *owner.front()[1]) -
                                                          ansekai::usage::account_totals(database, *owner.front()[0]).total(),
                                                      0);

    {
        WritingChanges reading;

        for (const auto &entry : ansekai::data::list_entries(database, game_id, player_id))
        {
            entries.push_back({{"key", entry.key}, {"value", ansekai::core::stored_json(entry.value)}, {"version", entry.version}});
        }
    }

    std::scoped_lock lock(mutex);

    database.query("INSERT INTO data_leases (game_id, player_id, node, token, expires_at) VALUES ($1, $2, $3, $4, now() + $5 * interval '1 second') "
                   "ON CONFLICT (game_id, player_id) DO UPDATE SET node = EXCLUDED.node, token = EXCLUDED.token, expires_at = EXCLUDED.expires_at",
                   {game_id, player_id, member, token, std::to_string(kLeaseLife.count())});

    // Changes of the one before that come once more are still known for what they are
    if (auto old = active.find(key); old != active.end())
    {
        sealed[old->second.token] = {Clock::now() + kSealedFor, game_id, player_id, old->second.node, std::move(old->second.written), {}};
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

        // One that ran out goes on too when nobody needed the data meanwhile
        if (lease != active.end() && lease->second.node == member)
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
json ansekai::data::leases::write_changes(Database &database, const std::string &member, const std::string &game_of_trip, const json &changes, json &gone)
{
    std::string game_id = ansekai::db::id(game_of_trip);
    json failed = json::array();
    std::set<std::string> told; // Tokens in gone
    auto give_up = Clock::now() + kChangesWait;
    auto refused = [&failed, &game_id](const std::string &key, const char *why) { failed.push_back({{"game", game_id}, {"key", key}, {"error", why}}); };

    auto tell_gone = [&told, &gone](const std::string &token)
    {
        if (told.insert(token).second)
        {
            gone.push_back(token);
        }
    };

    // The lease of a change takes nothing anymore
    auto closed = [&](const Change &change)
    {
        tell_gone(change.token);

        std::scoped_lock lock(mutex);
        uint64_t *written = written_of(change.token, change.key);

        // Before the first minutes of this server are over nobody knows whether it was written by the one before
        if (written == nullptr)
        {
            refused(change.key, "the lease is gone");
            changes_lost += Clock::now() - loaded_at > kSealedFor ? 1 : 0;
        }
        else if (change.number > *written)
        {
            // The home wrote after it, this change is older than that. One it wrote before comes once more with the next trip and is no loss
            *written = change.number;
            refused(change.key, "the game took the data of the player back before this change came");
            changes_lost++;
        }
    };

    for (const json &entry : changes.is_array() ? changes : json::array())
    {
        auto read = read_change(entry, game_id);

        if (!read)
        {
            continue;
        }

        Change change = std::move(*read);

        {
            std::scoped_lock lock(mutex);
            std::string node;
            std::string game;

            if (auto found = by_token.find(change.token); found != by_token.end())
            {
                const Lease &lease = active.at(found->second);

                node = lease.node;
                game = lease.game;
                change.player = lease.player;
            }
            else if (auto seal = sealed.find(change.token); seal != sealed.end())
            {
                node = seal->second.node;
                game = seal->second.game;
                change.player = seal->second.player;
                tell_gone(change.token);
            }

            // Only a lease of the game of this trip: one of another game the member once ran opens nothing through it
            if (!change.player.empty() && (node != member || game != game_id))
            {
                continue;
            }
        }

        if (change.player.empty())
        {
            closed(change);
            continue;
        }

        try
        {
            std::optional<std::chrono::milliseconds> in_line;

            for (bool done = false; !done;)
            {
                Outcome outcome = Outcome::Waits;

                try
                {
                    outcome = write_change(database, change, in_line);
                }
                catch (const ansekai::db::DatabaseError &error)
                {
                    // Two that waited for each other after all, or a row that took too long: this one tries again
                    if (!error.too_slow() && error.state() != kDeadlock)
                    {
                        throw;
                    }
                }

                done = outcome != Outcome::Waits;

                switch (outcome)
                {
                case Outcome::Written:
                    changes_written++;
                    break;
                case Outcome::Known:
                    break;
                case Outcome::Closed:
                    closed(change);
                    break;
                case Outcome::Missing:
                    refused(change.key, "the player is gone");
                    break;
                case Outcome::Full:
                    refused(change.key, "storage_full");
                    break;
                case Outcome::TooManyKeys:
                    refused(change.key, "too_many_keys");
                    break;
                case Outcome::Waits:
                    // The member brings the whole trip again, what is written already is known then
                    if (Clock::now() >= give_up)
                    {
                        throw ansekai::http::Busy("the data of players is in use");
                    }

                    std::this_thread::sleep_for(kChangeRetry);
                    in_line = std::max(std::chrono::duration_cast<std::chrono::milliseconds>(give_up - Clock::now()), std::chrono::milliseconds(1));
                    break;
                }
            }
        }
        catch (const ansekai::http::Busy &)
        {
            throw;
        }
        catch (const ansekai::db::DatabaseError &error)
        {
            // The database went away, the trip comes again
            if (error.unavailable())
            {
                throw;
            }

            refused(change.key, error.what());
        }
        catch (const std::exception &error)
        {
            refused(change.key, error.what());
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

    // One that ran out while this server was away too: its member went on with its rooms and brings their changes now
    database.query("DELETE FROM data_leases WHERE expires_at < now() - $1 * interval '1 second'", {std::to_string(std::chrono::seconds(kStaleLife).count())});

    for (const auto &row : database.query("SELECT game_id, player_id, node, token, extract(epoch FROM expires_at - now())::bigint FROM data_leases"))
    {
        std::string game = ansekai::db::id(*row[0]);
        std::string player = ansekai::db::id(*row[1]);
        std::string key = key_of(game, player);

        active[key] = Lease{game, player, *row[2], *row[3], Clock::now() + std::chrono::seconds(std::stoll(*row[4])), {}};
        by_token[*row[3]] = key;
    }

    loaded_at = Clock::now();
}

/**
 * Forget leases nobody renewed for long
 */
void ansekai::data::leases::forget_stale(Database &database)
{
    std::scoped_lock lock(mutex);

    for (auto lease = active.begin(); lease != active.end();)
    {
        auto next = std::next(lease);

        if (lease->second.expires + kStaleLife < Clock::now())
        {
            seal(database, lease);
        }

        lease = next;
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
    int64_t left_out = changes_lost.exchange(0);

    if (lost > 0)
    {
        ansekai::site::alerts::tell("Data of players was taken back without its last changes",
                                    std::to_string(lost) + " players held by servers that didn't answer, the changes of their last moments are lost");
    }

    if (left_out > 0)
    {
        ansekai::site::alerts::tell("Changes of player data were left out",
                                    std::to_string(left_out) + " changes of rooms on other servers came after their game needed the data, the logs of the rooms name the keys");
    }

    if (leases == 0 && given + back + lost + sent + written + left_out == 0)
    {
        return "";
    }

    return std::format("data of players lent to rooms on other servers: {} now, {} lent, {} taken back, {} taken back without an answer, {} writes sent to rooms, {} changes written, {} left out",
                       leases, given, back, lost, sent, written, left_out);
}
