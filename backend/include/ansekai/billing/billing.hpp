#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <stop_token>
#include <string>

// Plans that are paid for through Paddle: checkouts, cancels, the webhook that moves accounts between plans
// and the use above the credit of a plan, up to the overage limits of the developer, charged every week.
// A running subscription keeps its plan and interval, another one is bought once it ended
namespace ansekai::billing
{
    void configure(const core::Config &config);

    // Payments are on when Paddle has a key, a webhook secret and the prices of the plans
    bool enabled();

    // Does the account pay through a subscription that runs, its plan then only changes through Paddle
    bool subscribed(db::Database &database, const std::string &user_id);

    // The plan a month like 2026-11 is charged against, the best one the account had in it. Current is the one it has now
    std::string plan_of_month(db::Database &database, const std::string &user_id, const std::string &month, const std::string &current);

    // Write again what an account may spend above its plan, after its plan changed; the caller tells the homes of its games
    void refresh_limits(db::Database &database, const std::string &user_id);

    // The longest gift: ten years
    constexpr int kMaxGiftMonths = 120;

    enum class Gift
    {
        Done,
        Invalid,
        UnknownUser,
        NotAbove // The account has this plan or a better one already
    };

    // The admin gives an account a paid plan for some months without payment, it ends by itself; a gift of the plan that runs goes on after it
    Gift give_plan(db::Database &database, const std::string &user_id, const std::string &plan, int months, const std::string &given_by);

    enum class Cancel
    {
        Done,
        UnknownUser,
        NothingToCancel, // The account is on the free plan already
        PaddleFailed     // Paddle didn't cancel the subscription, nothing changed
    };

    // The admin ends the paid plan of an account now: its gifts end, a subscription is canceled at once, the account goes to the free plan
    // and the games above its game limit are locked
    Cancel cancel_plan(db::Database &database, const std::string &user_id);

    void add_routes(http::Router &router);

    // Plans paid until a time that passed go down, the use above a plan is charged every week, only the main does it
    // It has a thread of its own: a call to Paddle may take seconds and the tick of the server can't wait for it
    void run(std::stop_token stop);
} // namespace ansekai::billing
