#pragma once

#include "ansekai/http/router.hpp"

// The page Plans of the admin side: making, changing, selling, stopping and deleting plans, and the prices of Paddle each one is sold for. What can take money
// from people or give plans away is a critical action of the admin side, its words come from here. See site/critical.hpp
namespace ansekai::billing
{
    void add_plan_routes(http::Router &router);
} // namespace ansekai::billing
