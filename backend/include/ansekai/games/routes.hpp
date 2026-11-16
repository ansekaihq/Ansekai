#pragma once

#include "ansekai/games/modules.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json_fwd.hpp>

namespace ansekai::games
{
    // Add the routes of /api/games, /api/game and /api/plan
    void add_routes(http::Router &router);

    // Get the settings of a module as the panel sees them
    nlohmann::json module_json(const ModuleConfig &config);
} // namespace ansekai::games
