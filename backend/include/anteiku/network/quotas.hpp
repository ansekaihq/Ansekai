#pragma once

#include "anteiku/db/database.hpp"
#include "anteiku/http/router.hpp"

#include <string>

namespace anteiku::network::quotas
{
    // On the main: ask every member about the accounts with games on it, keep what they say and give each server its share of every plan
    // A member that doesn't answer keeps the share it has, the account can't go over its plan while the main is away
    void balance(db::Database &database);

    // On the main: put the totals of the account in the usage answer of a game that came from its home
    void patch_usage(db::Database &database, const std::string &user_id, std::string &body);

    // Add the routes the main calls on a node
    void add_routes(http::Router &router);
} // namespace anteiku::network::quotas
