#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <stop_token>
#include <string>

// Plans that are paid for through Paddle: checkouts, changes, cancels, the webhook that moves accounts between plans
// and the use above a plan that is charged once a month
namespace ansekai::billing
{
    void configure(const core::Config &config);

    // Payments are on when Paddle has a key, a webhook secret and the prices of the plans
    bool enabled();

    // Does the account pay through a subscription that runs, its plan then only changes through Paddle
    bool subscribed(db::Database &database, const std::string &user_id);

    void add_routes(http::Router &router);

    // Plans paid until a time that passed go down, the use of a month that ended is charged, only the main does it
    // It has a thread of its own: a call to Paddle may take seconds and the tick of the server can't wait for it
    void run(std::stop_token stop);
} // namespace ansekai::billing
