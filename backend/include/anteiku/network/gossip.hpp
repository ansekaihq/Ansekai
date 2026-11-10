#pragma once

#include "anteiku/core/config.hpp"

#include <cstdint>
#include <map>
#include <string>

namespace anteiku::network::gossip
{
    // What this server knows of a member now
    struct Health
    {
        std::string status; // alive, suspect or dead
        int64_t last_seen;  // Milliseconds since 1970, 0 means never heard from
    };

    // Watch the members on the current thread, it waits until this server is in a network
    // Every second one member gets a ping, one that doesn't answer is suspect and then dead, news rides on the pings
    void run(const core::Config &config);

    // A member that was admitted over HTTP, gossip tells the others
    void admit(const std::string &name, const std::string &role, const std::string &region, uint16_t port);

    // The health of every member by name, this server included
    std::map<std::string, Health> health();
} // namespace anteiku::network::gossip
