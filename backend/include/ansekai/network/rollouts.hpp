#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

#include <stop_token>

// The main takes every release it signs to its nodes: one node first, the canary, then a few at once
// A node is asked through a call, takes the newest release of the network as root when its rooms ended, and is done when gossip shows it
// A node that fails stops the rollout until the admin tries it again or skips it, a newer release replaces the rollout
namespace ansekai::network::rollouts
{
    // Watch the releases of the main and take them to the nodes on the current thread until the stop, only a main does anything
    void run(std::stop_token stop, const core::Config &config);

    // Add the routes of the rollout on the network page of the admin side
    void add_routes(http::Router &router);
} // namespace ansekai::network::rollouts
