#pragma once

#include "ansekai/http/router.hpp"

// The use of accounts on the servers, for the Network page of the admin side: since when each server counts, what waits because a server tells more than it
// should, and who keeps more than the plan has on all servers together
namespace ansekai::billing
{
    void add_use_routes(http::Router &router);
} // namespace ansekai::billing
