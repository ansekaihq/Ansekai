#pragma once

#include "anteiku/core/config.hpp"
#include "anteiku/http/router.hpp"

namespace anteiku::auth
{
    // Add the routes of /api/auth, the config must live as long as the router
    void add_routes(http::Router &router, const core::Config &config);
} // namespace anteiku::auth
