#pragma once

#include "ansekai/core/config.hpp"

#include <chrono>
#include <cstdint>

// A server that is about to take a new release: it opens no new rooms and lets the ones it has end
// release.sh asks for it with a file, the server reads it every tick and writes back how many rooms are left
// Empty rooms close after a while, the rest at the deadline, then release.sh installs and the server starts fresh
namespace ansekai::network::updating
{
    struct State
    {
        bool active = false;
        int64_t deadline = 0; // Milliseconds since 1970, every room still open then is closed
        int64_t rooms = 0;    // The rooms that still run here, as the last tick counted them
    };

    // Where release.sh asks and how long an empty room stays, before any thread asks for the state
    void configure(const core::Config &config);

    // Is this server updating now
    State state();

    // How long a room stays empty on a server that updates before it closes
    std::chrono::seconds empty_close();

    // Read what release.sh asked and tell it the rooms that are left, the ticker calls it
    void refresh(int64_t rooms);

    // Move the deadline, sooner or now; false when this server isn't updating
    bool set_deadline(int64_t deadline);
} // namespace ansekai::network::updating
