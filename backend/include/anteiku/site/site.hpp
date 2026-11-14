#pragma once

#include "anteiku/auth/accounts.hpp"
#include "anteiku/core/config.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/http/router.hpp"

#include <memory>
#include <optional>
#include <string>

namespace anteiku::site
{
    // How this server presents itself, a copy lives in memory so a request never waits for the database to learn it
    struct Settings
    {
        bool setup_done = false;
        std::string language = "en";
        bool is_public = false;
        bool landing = false;
        bool sign_in = true;
        bool sign_up = true;
        std::string admin_path;
        std::string content = "{}"; // JSON
        std::string role = "main";  // A node has no site, only games and the network
        std::string network_id;
        std::string network_secret;
        std::string node_name;
        std::string gossip_key;
        std::string region;
        std::string ticket_public;
        std::string ticket_private; // Only the main has it
        std::string certificate;    // JSON, signed by the main
        std::string member_secret;  // Only on a node, it proves to the main who this server is
        bool unlimited = false;     // Everyone has the unlimited plan, nobody pays
    };

    // Read the settings from the database, it runs at start and after every change
    void load(db::Database &database);

    // Get the settings that are in memory
    std::shared_ptr<const Settings> settings();

    // Did the request come from this machine, the frontend tells the address of its own client in a header only it can set
    bool is_local(const http::Request &request);

    // The admin that knows the path of the admin side, the same check guards every route of it
    std::optional<auth::User> admin_of(const http::Request &request);

    // Answer a request that this server doesn't show to its sender, empty means that it can go on
    // Before setup only this machine is answered, after it a private site still lets games reach their API
    std::optional<http::Response> gate(const http::Request &request);

    // Add the routes of /api/site, /api/setup and /api/admin, the config must live as long as the router
    void add_routes(http::Router &router, const core::Config &config);

    // Add the routes of the docs: the published ones for the docs site, and writing them on the admin side
    void add_doc_routes(http::Router &router);

    // Add the routes of the accounts on the admin side: the list with their games, suspending and banning
    void add_user_routes(http::Router &router);

    // Add the route of the observation page: the health, calls and counts of the network as this server sees them
    void add_observe_routes(http::Router &router);
} // namespace anteiku::site
