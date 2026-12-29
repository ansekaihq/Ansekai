#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <stop_token>

// What the admin gives the people of a jam: a plan above Solo for some months, or balance. To everybody, to those with a game in the jam or to one person,
// at once or when the jam ends. A request only writes the gift down, the thread of the jams hands it out
namespace ansekai::jams::gifts
{
    // Hand out what is due, a page of people of each gift. True while more of them wait
    bool work(db::Database &database, const std::stop_token &stop);

    // Add the routes of the gifts under /api/admin/jams
    void add_routes(http::Router &router);
} // namespace ansekai::jams::gifts
