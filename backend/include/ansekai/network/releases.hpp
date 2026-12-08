#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

namespace ansekai::network::releases
{
    // Add the routes that give a member the release of this server and its package, only to a member that knows the key of the network
    // Nothing here is trusted by the one who asks: release.sh checks the signatures against its own root key
    void add_routes(http::Router &router, const core::Config &config);
} // namespace ansekai::network::releases
