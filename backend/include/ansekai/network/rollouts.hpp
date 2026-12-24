#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <cstdint>
#include <optional>
#include <stop_token>

// The main takes every release it signed and runs itself to its nodes: one node first, the canary, then a few at once
// A node is asked through a call, takes the newest release of the network as root when its rooms ended, and is done when it says it passed its
// health check
// A node that fails stops the rollout until the admin tries it again or skips it, a newer release replaces the rollout
namespace ansekai::network::rollouts
{
    // Watch the releases of the main and take them to the nodes on the current thread until the stop, only a main does anything
    void run(std::stop_token stop, const core::Config &config);

    // The newest release whose canary ran it long enough: what a node takes on its own start, nothing when no rollout came that far
    std::optional<int64_t> approved(db::Database &database);

    // Whether the newest rollout goes on and a node was asked for its release in the last minutes and isn't done
    bool asking(db::Database &database);

    // Add the routes of the rollout on the network page of the admin side
    void add_routes(http::Router &router);
} // namespace ansekai::network::rollouts
