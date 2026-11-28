#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <stop_token>
#include <string>

// A room on another server than its game reaches the data of the game on the home of the game, a trip that takes longer than a tick.
// So the server of the room keeps copies: writes answer at once and go to the home in order a moment later, reads answer from a copy
// that this server keeps fresh. Only a call that needs the answer of the home waits for it, with the writes before it in the same trip.
// The data of a player in a room here is held here altogether while the room uses it: increments and versions answer at once too
namespace ansekai::rooms::remote_data
{
    // What a call did, for the warning in the logs of the room
    struct Answer
    {
        nlohmann::json value; // {"n": count, "values": {"1": ...}} or {"error": text}, as the home answers
        int64_t waited_micros = 0; // Time spent waiting for the home, 0 when a copy answered
    };

    // Run ansekai.<module>.<name> of a room for its game on the home
    Answer call(const std::string &home, const std::string &game_id, const std::string &room_id, const std::string &module, const std::string &name,
                const nlohmann::json &arguments);

    // The home takes back the data of a player, or only the changes the rooms here made to it: they go to the home before this returns
    nlohmann::json take(const std::string &home, const std::string &game_id, const std::string &player, const std::string &token, bool release);

    // A write the home was asked for, on data held here: done here like a call of a room, with the value and version of the key after it
    nlohmann::json apply(const std::string &home, const std::string &game_id, const std::string &player, const std::string &token, const std::string &name,
                         const nlohmann::json &arguments);

    // Send the waiting writes and keep the copies fresh, on the current thread until the stop
    void run(std::stop_token stop);
} // namespace ansekai::rooms::remote_data
