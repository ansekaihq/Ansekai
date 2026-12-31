#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

namespace ansekai::network::copies
{
    // Add the routes that give a member the locked copies of this server, only to one that knows the key of the network. ansekai-backup makes them as
    // root and only the owner's key opens them, this server can't change one. Who takes them checks the signature against a key root there was given:
    // nothing said here is believed
    void add_routes(http::Router &router, const core::Config &config);
} // namespace ansekai::network::copies
