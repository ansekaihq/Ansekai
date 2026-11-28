#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <stop_token>
#include <string>

// A room on another server than its game reaches the data of the game on the home of the game, a trip that takes longer than a tick.
// So the server of the room keeps copies: writes answer at once and go to the home in order a moment later, reads answer from a copy
// that this server keeps fresh. Only a call that needs the answer of the home waits for it, with the writes before it in the same trip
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

    // Send the waiting writes and keep the copies fresh, on the current thread until the stop
    void run(std::stop_token stop);
} // namespace ansekai::rooms::remote_data
