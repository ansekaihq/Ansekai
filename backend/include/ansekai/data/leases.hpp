#pragma once

#include "ansekai/db/database.hpp"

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
    std::optional<nlohmann::json> grant(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &member);

    // Keep the leases of a member that it still uses, give the tokens that are still good; the others it gave up
    nlohmann::json renew(db::Database &database, const std::string &member, const nlohmann::json &keep, const nlohmann::json &release);

    // Write the changes a member made under its leases: each once and in order, a change of a lease that was taken back is dropped
    // Gives the changes that couldn't be written, for the logs
    nlohmann::json write_changes(db::Database &database, const std::string &member, const std::string &game_id, const nlohmann::json &changes);

    // The member that sent the request this thread works on, a lease of that member needs no call back to it
    void set_caller(std::string member);

    // Load the leases at start
    void load(db::Database &database);

    // What the leases did since the last report, for the log: empty when nothing happened
    std::string report();
} // namespace ansekai::data::leases
