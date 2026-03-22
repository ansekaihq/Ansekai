#pragma once

#include "anteiku/core/config.hpp"
#include "anteiku/http/router.hpp"
#include "anteiku/link/sessions.hpp"

#include <string>
#include <string_view>

namespace anteiku::players
{
    // Add the routes of /api/players and /api/link, game clients call them with the key of their game
    // The config and the table must live as long as the router
    void add_routes(http::Router &router, const core::Config &config, link::SessionTable &sessions);

    // Answer a message that came from the link server
    std::string link_call(const std::string &game_id, std::string_view transport, std::string_view ip, std::string_view message);
} // namespace anteiku::players
