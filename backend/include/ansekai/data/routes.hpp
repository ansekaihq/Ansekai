#pragma once

#include "ansekai/http/router.hpp"
#include "ansekai/players/players.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string_view>

namespace ansekai::data
{
    // Add the routes of /api/data for game clients and /api/game/data for the panel
    void add_routes(http::Router &router);

    // Run a call of a game client, every connection ends here
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token);
} // namespace ansekai::data
