#pragma once

#include "ansekai/realtime/realtime.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>

// The home of a game tells the servers that keep copies of its data what changed, instead of them asking all the time:
// paths of the Realtime Database, the Player Data of players that aren't in their rooms, and keys of the Cache
namespace ansekai::rooms::watch
{
    // A member keeps copies of a topic: "realtime <path>" for a path and the paths below it, "data <player>", "cache <key> <player>"
    // It says so again with every read, a topic it stops reading is forgotten
    void want(const std::string &member, const std::string &game_id, const std::string &topic);

    // A number that only grows on this server, a copy of Player Data or the Cache keeps the one of what it holds
    int64_t stamp();

    // A path of a game changed, after its transaction ended
    void changed(const std::string &game_id, const realtime::Change &change);

    // A key of Player Data changed, empty value means that it was deleted; it waits for the transaction of the thread to end
    void data_changed(const std::string &game_id, const std::string &player, const std::string &key, const std::optional<std::string> &value);

    // A key of the Cache changed, a player key names its player
    void cache_changed(const std::string &game_id, const std::string &player, const std::string &key, const std::optional<std::string> &value);

    // Send the changes to the members that keep copies of them, on the current thread until the stop
    void run(std::stop_token stop);
} // namespace ansekai::rooms::watch
