#pragma once

#include "ansekai/http/router.hpp"

namespace ansekai::content
{
    // Add the route of /api/content for game clients and /api/game/content for the panel
    void add_routes(http::Router &router);
} // namespace ansekai::content
