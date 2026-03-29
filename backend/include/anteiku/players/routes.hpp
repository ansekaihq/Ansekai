#pragma once

#include "anteiku/http/router.hpp"

namespace anteiku::players
{
    // Add the routes of /api/players, game clients call them with the key of their game
    void add_routes(http::Router &router);
} // namespace anteiku::players
