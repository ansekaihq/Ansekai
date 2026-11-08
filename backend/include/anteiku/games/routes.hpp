#pragma once

#include "anteiku/games/modules.hpp"
#include "anteiku/http/router.hpp"

#include <nlohmann/json_fwd.hpp>

namespace anteiku::games
{
    // Add the routes of /api/games, /api/game and /api/plan
    void add_routes(http::Router &router);

    // Get the settings of a module as the panel sees them
    nlohmann::json module_json(const ModuleConfig &config);
} // namespace anteiku::games
