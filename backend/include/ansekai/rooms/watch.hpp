#pragma once

#include "ansekai/realtime/realtime.hpp"

#include <stop_token>
#include <string>

// The home of a game tells the servers that keep copies of its Realtime Database what changed, instead of them asking all the time
namespace ansekai::rooms::watch
{
    // A member keeps a copy of a path, or of the paths below it; it says so again with every read, a path it stops reading is forgotten
    void want(const std::string &member, const std::string &game_id, const std::string &path);

    // A path of a game changed, after its transaction ended
    void changed(const std::string &game_id, const realtime::Change &change);

    // Send the changes to the members that keep copies of them, on the current thread until the stop
    void run(std::stop_token stop);
} // namespace ansekai::rooms::watch
