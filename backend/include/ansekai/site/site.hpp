#pragma once

#include "ansekai/auth/accounts.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <chrono>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace ansekai::site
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
        std::string member_private = {}; // The key this server signs gossip and calls of members with, its own and nobody else's
        std::string member_public = {};  // In its certificate, every member checks it with that
        bool unlimited = false;     // Everyone has the unlimited plan, nobody pays
        bool pre_registration = false; // A sign up waits for the admin instead of making an account
        std::string peer_transport = "tcp"; // How members call each other: http, tcp or quic
        std::string docs_url = "";          // The docs of this site, empty hides the link of the landing
        std::string heartbeat_url = "";     // An outside service hears this server every minute here, only the admin sees it
        std::string legal = "{}";           // JSON: name, address, email and country of who sells through this site, the legal pages name it
        std::string paddle_environment = "";  // sandbox or production as the admin picked it, empty keeps the one of the env file
        bool payments_enabled = true;         // Off, nothing is sold in either environment, the admin turns it on
        std::string payments_note = "";       // What the checkout says while payments are off, empty keeps the text of the panel
        bool plan_requests = false;           // Accounts may ask the admin for a plan with a form, with payments on or off
        std::string alerts = "{}";            // JSON: email, telegramToken, telegramChat, discordWebhook
        std::string trials = "{}";            // JSON: a paid plan and whether its free trial is on, a plan that isn't named has it on
        std::string prices = "{}";            // JSON: the prices of Paddle the plans are sold for and were, by environment. billing/prices.hpp reads it
        std::string scylla_user = "";           // The login of ScyllaDB from the admin side, a node has it from the main
        std::string scylla_password = "";
    };

    // Read the settings from the database, it runs at start and after every change
    void load(db::Database &database);

    // Get the settings that are in memory
    std::shared_ptr<const Settings> settings();

    // Did the request come from this machine, the frontend tells the address of its own client in a header only it can set
    bool is_local(const http::Request &request);

    // The admin that knows the path of the admin side and whose session opened it with everything, the same check guards every route of it.
    // An admin that signs in without a second step gets nothing here until it sets one up, unless set_second_step_required(false) was called
    std::optional<auth::User> admin_of(const http::Request &request);

    // The same admin before its session opened the admin side: only the routes that tell the panel to ask for that and that open and lock it use this
    std::optional<auth::User> admin_before_unlock(const http::Request &request);

    // The same admin whether or not it has a second step: only the routes that set it up and tell the panel to ask for it use this
    std::optional<auth::User> admin_before_second_step(const http::Request &request);

    // Does every admin need a second step, on at the start. Off, the admin side also opens with the sign in and critical actions ask for nothing:
    // the tests of the panel and a server of its own on a machine at home
    void set_second_step_required(bool required);
    bool second_step_required();

    // Answer a request that this server doesn't show to its sender, empty means that it can go on
    // Before setup only this machine is answered, after it a private site still lets games reach their API
    std::optional<http::Response> gate(const http::Request &request);

    // Add the routes of /api/site, /api/setup and /api/admin, the config must live as long as the router
    void add_routes(http::Router &router, const core::Config &config);

    // With pre-registration on, a sign up whose email was checked leaves a request for the admin, the answer tells it so
    http::Response pre_register(db::Database &database, const std::string &email, const std::string &display_name, const std::string &password_hash, const std::string &came_from);

    // The same for someone who came with Google, the result is the state of its request: pending or rejected
    std::string pre_register_google(db::Database &database, const std::string &google_id, const std::string &email, const std::string &display_name, const std::string &came_from);

    // The admin turned this email away, not even a game jam lets it in
    bool turned_away(db::Database &database, const std::string &email, const std::string &google_id = "");

    // An account came another way than over the request, which waits for nothing any more
    void close_request(db::Database &database, const std::string &email);

    // Where the request of a password that matches it stands, empty when there is none, a sign in that failed tells it
    std::string pre_registration_state(db::Database &database, const std::string &email, const std::string &password);

    // Add the routes of the pre-registrations on the admin side: the list, letting someone in and turning someone away
    void add_pre_registration_routes(http::Router &router);

    // Add the routes of the plan requests: asking for a plan with the form, and the list and the decisions on the admin side
    void add_plan_request_routes(http::Router &router);

    // Add the routes of the docs: the published ones for the docs site, and writing them on the admin side
    void add_doc_routes(http::Router &router);

    // Add the routes of the accounts on the admin side: the list with their games, suspending and banning
    void add_user_routes(http::Router &router);

    // Add the route of the observation page: the health, calls and counts of the network as this server sees them
    void add_observe_routes(http::Router &router);

    // The status of the network on the main: every minute it counts the regions that answer, opens and closes outages, counts the numbers and beats the heartbeat
    // A minute is shorter in the tests
    void run_status(std::stop_token stop, std::chrono::seconds minute);

    // Add /api/site/status for the landing and the incidents of the admin side
    void add_status_routes(http::Router &router);

    // On the main: the live clients of the whole network and the matches of the last day, every member tells its own
    void count_numbers(db::Database &database);

    // Add /api/site/numbers for the strip of the landing, the route the main asks members on, and the games the admin can show
    void add_numbers_routes(http::Router &router);
} // namespace ansekai::site
