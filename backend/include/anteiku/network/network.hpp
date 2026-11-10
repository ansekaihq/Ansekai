#pragma once

#include "anteiku/core/config.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/http/router.hpp"

#include <nlohmann/json.hpp>

namespace anteiku::network
{
    // Run at start, after the settings are loaded
    // A main from before networks gets one, a new server with a key in .env joins without the setup page
    void start(db::Database &database, const core::Config &config);

    // Make the network of a main that was just set up, inside the transaction of the setup
    void create(db::Database &database, const core::Config &config);

    // The setup of a node: join through a seed and keep what it tells, the body is the one of the setup page
    http::Response setup_node(const nlohmann::json &body, const core::Config &config);

    // Add the routes of /api/network and of the network page of the admin side
    void add_routes(http::Router &router);
} // namespace anteiku::network
