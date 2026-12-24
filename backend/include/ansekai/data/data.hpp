#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ansekai::data
{
    inline constexpr std::size_t kMaxValueSize = 12 * 1024; // A request has 16 KB, this leaves room for the rest of it
    inline constexpr int kMaxKeysPerPlayer = 100;

    // Who reaches a key from a game client, the panel and server side code reach everything
    enum class Access
    {
        Private, // Only its player
        Public,  // Every player reads, its player writes
        Server   // Its player reads, nobody writes from a client
    };

    struct Rules
    {
        Access default_access = Access::Private;
        std::map<std::string, Access> keys;

        // Get the access of a key
        Access access_of(const std::string &key) const;
    };

    struct Entry
    {
        std::string key;
        std::string value; // JSON
        int64_t version = 0;
        std::string updated_at;
    };

    enum class Write
    {
        Done,
        VersionConflict, // Someone wrote after the client read
        TooManyKeys,
        NotANumber, // Or a sum that no number can hold
        StorageFull, // The cloud saves of the plan are full
        NoPlayer     // Deleted a moment ago, or never one of this game
    };

    // Is the text a good key
    bool valid_key(std::string_view key);

    // Can PostgreSQL keep this JSON, it refuses a zero character and a very deep value only costs stack
    bool storable(const nlohmann::json &value, int depth = 0);

    // Is the text a good access name
    bool known_access(std::string_view name);

    // Stand in line for the data of a player inside a transaction. The numbers of the game come first, every write moves them, and the player after them:
    // whoever takes the two the other way around waits for one that waits for it, like code that gives coins to a player who saves at that moment.
    // False when the game has no such player; an empty id stands in line for the numbers of the game alone
    bool line_up(db::Database &database, const std::string &game_id, const std::string &player_id);

    // Read the rules from the settings of the module, unknown values fall back to private
    Rules parse_rules(const std::string &settings);

    // Get one value, empty means that the player has no such key
    std::optional<Entry> get_entry(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &key);

    // Get all values of a player
    std::vector<Entry> list_entries(db::Database &database, const std::string &game_id, const std::string &player_id);

    // Write a value, with a version it only goes through if nobody wrote since, version zero means that the key must not exist
    Write set_entry(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                    const std::string &value, std::optional<int64_t> version, Entry &entry);

    // Delete a value, false means that the key isn't there or the version is old
    bool delete_entry(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                      std::optional<int64_t> version);

    // Add to a number in one step, two clients can't lose each other's change
    Write increment_entry(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                          const std::string &amount, Entry &entry);
} // namespace ansekai::data
