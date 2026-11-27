#pragma once

#include "ansekai/db/database.hpp"

#include <cstdint>
#include <map>
#include <string>

namespace ansekai::usage
{
    // What the main tells every server about the spending of an account
    struct SpendRules
    {
        bool enforced = false;              // Off without payments and for the unlimited plan
        int64_t credit = 0;                 // Cents of use in a month that the plan pays for
        int64_t account = 0;                // Cents above the credit the account allows, 0 while nothing can be charged
        std::map<std::string, int64_t> games; // The same for each game, a game left out allows nothing
    };

    // The rules as the main wrote them for this account
    SpendRules rules_of(db::Database &database, const std::string &user_id);

    // Where an account stands in the month that runs, in cents
    struct Standing
    {
        int64_t used = 0;     // Every game on every server
        int64_t credit = 0;
        int64_t overage = 0;  // What is above the credit
        bool reached = false; // The limit of the account is reached
    };

    Standing standing_of(db::Database &database, const std::string &user_id);

    // Has a game used what its overage limits allow, then everything that costs stops until the month ends or a limit goes up
    // Sign in and Player Data go on, the plan pays for them
    bool over_limit(const std::string &game_id);

    // Compare the use of the games of this server with their limits and stop the ones over them, the thread that shares usage does it
    void check_limits(db::Database &database);
} // namespace ansekai::usage
