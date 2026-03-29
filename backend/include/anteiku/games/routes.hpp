#pragma once

#include "anteiku/http/router.hpp"

namespace anteiku::games
{
    // Add the routes of /api/games, /api/game and /api/plan
    void add_routes(http::Router &router);
} // namespace anteiku::games
