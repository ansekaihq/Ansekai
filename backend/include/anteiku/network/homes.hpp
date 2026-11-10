#pragma once

#include "anteiku/db/database.hpp"
#include "anteiku/http/router.hpp"

#include <chrono>
#include <expected>
#include <optional>
#include <string>

namespace anteiku::network::homes
{
    // The member a new game goes to, it stays there for life
    struct Placement
    {
        std::string name;
        std::string region;
    };

    // A note signed with the key of gossip: this user is signed in on the main, for a short time
    std::string ticket(const std::string &user_id, std::chrono::seconds life);

    // The user of a valid ticket in the X-Anteiku-Ticket header or the ticket query, it doesn't block
    std::optional<std::string> ticket_user(const http::Request &request);

    // On the main: a request of the panel for a game on another member goes there, empty means that it runs here
    std::optional<http::Response> forward(const http::Request &request);

    // On the main: a game client that came here for a game on another member learns its home, it doesn't block
    std::optional<http::Response> misdirected(const http::Request &request);

    // Remember the keys of games on other members, at start
    void load(db::Database &database);

    // Pick the healthy member of a region with the fewest games, empty region means the region of this server
    std::expected<Placement, http::Response> place(db::Database &database, const std::string &region);

    // Make a game that the main just wrote on its home, inside the transaction of the main, empty means that it worked
    std::optional<http::Response> create_remote(db::Database &database, const std::string &home, const std::string &game_id);

    // Tell the members with games of an account about its new plan, a member that is down hears it with the next change
    void push_user(db::Database &database, const std::string &user_id);

    // Is the home of a game down as far as gossip knows
    bool down(const std::string &home);

    // Add /api/regions, /api/game/ticket and the routes that members call on each other
    void add_routes(http::Router &router);
} // namespace anteiku::network::homes
