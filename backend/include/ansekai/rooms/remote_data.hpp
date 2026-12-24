#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <future>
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
        std::shared_future<nlohmann::json> later = {}; // Set instead of the value when the answer comes later, the code of the room goes on meanwhile
    };

    // Run ansekai.<module>.<name> of a room for its game on the home
    // With later, a call that needs a trip answers at once with a future, the room waits only in the code that made the call
    Answer call(const std::string &home, const std::string &game_id, const std::string &room_id, const std::string &module, const std::string &name,
                const nlohmann::json &arguments, bool later = false);

    // The home takes back the data of a player, or only the changes the rooms here made to it: they go to the home before this returns,
    // or in "changes" of the answer for a home that writes them itself
    nlohmann::json take(const std::string &home, const std::string &game_id, const std::string &player, const std::string &token, bool release, bool with_answer);

    // A write the home was asked for, on data held here: done here like a call of a room, with the value and version of the key after it
    nlohmann::json apply(const std::string &home, const std::string &game_id, const std::string &player, const std::string &token, const std::string &name,
                         const nlohmann::json &arguments);

    // Changes the home sent of paths this server keeps copies of, each with its revision
    void changed(const std::string &home, const std::string &game_id, const nlohmann::json &changes);

    // What the copies, the waiting writes and the trips home are, for the log: empty when nothing happened
    std::string report();

    // A server that stops sends what it still has and gives the data of players back, the home writes it before the leases end
    void flush_all();

    // Send the waiting writes and keep the copies fresh, on the current thread until the stop
    void run(std::stop_token stop);
} // namespace ansekai::rooms::remote_data
