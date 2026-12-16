#pragma once

#include "ansekai/core/config.hpp"

#include <cstdint>
#include <map>
#include <string>

namespace ansekai::network::gossip
{
    // What this server knows of a member now
    struct Health
    {
        std::string status; // alive, suspect or dead
        int64_t last_seen;  // Milliseconds since 1970, 0 means never heard from
        std::string software = {}; // The build it runs, empty until it said so
        int oldest = 0;            // The formats it reads, 0 until it said so
        int newest = 0;
        uint16_t peer = 0;         // Its port for calls of members over TCP and QUIC, 0 until it said so
        int64_t update = 0;        // The deadline of the update it is in, 0 when it isn't updating: it takes no new rooms
        int64_t rooms = 0;         // The rooms it still runs while it updates
        std::string key = {};      // What it signs with, from its certificate, empty for a member from before member keys
    };

    // Watch the members on the current thread, it waits until this server is in a network
    // Every second one member gets a ping, one that doesn't answer is suspect and then dead, news rides on the pings
    void run(const core::Config &config);

    // A member that was admitted over HTTP with the certificate the main gave it, gossip tells the others
    void admit(const std::string &name, const std::string &role, const std::string &region, uint16_t port, const std::string &certificate);

    // Stop hearing a member the main took out, news about it is ignored from now on
    void forget(const std::string &name);

    // Drop a member the main forgot, its name may join again with a new certificate
    void drop(const std::string &name);

    // The health of every member by name, this server included
    std::map<std::string, Health> health();
} // namespace ansekai::network::gossip
