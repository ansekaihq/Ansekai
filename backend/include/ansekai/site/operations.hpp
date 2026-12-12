#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

#include <stop_token>

// What the admin runs outside the code: the stores the SDKs are on and the servers it pays for.
// The main looks at every store against the latest release on GitHub and tells the admins of one that stays behind,
// and asks AWS once a day what EC2 cost
namespace ansekai::site::operations
{
    void configure(const core::Config &config);

    // Look at the stores and the costs when they are due, on the current thread until the stop
    void run(std::stop_token stop);

    // The Operations page of the admin side
    void add_routes(http::Router &router);
} // namespace ansekai::site::operations
