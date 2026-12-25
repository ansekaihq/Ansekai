#pragma once

#include "ansekai/db/database.hpp"

#include <chrono>
#include <nlohmann/json.hpp>

#include <optional>
#include <string>

// While a player plays in a room on another server than its game, that server holds the data of the player: the room reads and writes it
// in memory, with increments and versions, and sends the changes home in order. The home asks for it back before it touches the data itself
namespace ansekai::data::leases
{
    // Before the home reads or writes the data of a player: a write, or a read inside a transaction that may write after it, takes the data back,
    // a read alone only takes the changes the room didn't send yet. The changes of the room are written before it returns
    void before_access(db::Database &database, const std::string &game_id, const std::string &player_id, bool write);

    // A single write of the home on data a member holds goes to that member, which keeps the data and answers as the home would
    // The call is ansekai.data.<name> with its arguments, the answer has "answer" and the value and version of the key after it
    // Empty when no member holds the data or it didn't answer: then the home takes the data back and writes it itself
    std::optional<nlohmann::json> forward(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &name,
                                          const nlohmann::json &arguments);

    // The data of a player for a room on a member: the token of the lease and every entry with its version, empty when the player isn't of the game
    // The start names the run of the member that asks: another one gets a lease of its own, nothing of the run before counts under it
    std::optional<nlohmann::json> grant(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &member, const std::string &start);

    // Keep the leases of a member that it still uses, give the tokens that are still good; the others it gave up
    // One that ran out while a server or the network was away goes on, unless somebody else needed the data meanwhile
    nlohmann::json renew(db::Database &database, const std::string &member, const nlohmann::json &keep, const nlohmann::json &release);

    // Write the changes a member made under its leases: each once and in order. A lease that ran out still takes them, only one that was taken back
    // doesn't: the home wrote after it. Throws when something is in the way of a change that may pass, like a database that is away: the trip comes again
    // The tokens of leases that are gone are added to gone, the member still counts on them. The changes that can't be written are added to failed, for
    // the logs: each once, however often its trip comes, and also when this throws
    // They wait this long in all for players that runs hold, then it throws http::Busy
    void write_changes(db::Database &database, const std::string &member, const std::string &game_id, const nlohmann::json &changes, nlohmann::json &gone,
                       nlohmann::json &failed, std::chrono::milliseconds wait = std::chrono::seconds(5));

    // The member that sent the request this thread works on, a lease of that member needs no call back to it
    void set_caller(std::string member);

    // Load the leases at start, before anybody can reach the data of a player
    void load(db::Database &database);

    // Forget the leases of members that weren't heard of for an hour
    void forget_stale(db::Database &database);

    // What the leases did since the last report, for the log: empty when nothing happened
    std::string report();
} // namespace ansekai::data::leases
