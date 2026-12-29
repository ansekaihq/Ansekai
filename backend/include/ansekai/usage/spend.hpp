#pragma once

#include "ansekai/db/database.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>

namespace ansekai::usage
{
    // What the main tells every server about the spending of an account
    struct SpendRules
    {
        bool enforced = false;              // Off without payments and for the unlimited plan
        int64_t credit = 0;                 // Cents of use in a month that nobody pays for: what the plan has, and what was used while payments were off
        int64_t free = 0;                   // The second part of it
        std::map<std::string, int64_t> waiting; // Servers that didn't tell yet what they counted before payments ran, with the cents that count there: nothing else of them does
        int64_t account = 0;                // Cents above the credit the account allows, 0 while nothing can be charged
        std::map<std::string, int64_t> games; // The same for each game, a game left out allows nothing
        int64_t hard = -1;                    // Cents above the credit where running loops and rooms stop too, below it the limit only takes nothing new; -1 is the account
        int64_t runs = -1;                    // Plugin runs of the month that cost nothing, -1 are those of the plan. A better one that ended within the month still counts
        double multiplier = 1;                // What use on regions above the free ones counts for, above 1 only on Solo
        std::set<std::string> extra_regions;  // Games that open rooms in every region, Solo pays for it
    };

    // What use in regions above the free ones counts for: twice with two regions, a tenth more for each one after, three times at most
    double region_multiplier(int regions);

    // The rules as the main wrote them for this account
    SpendRules rules_of(db::Database &database, const std::string &user_id);

    // Where an account stands in the month that runs, in cents
    struct Standing
    {
        int64_t used = 0;     // Every game on every server that counts
        int64_t credit = 0;
        int64_t free = 0;     // The part of the credit that was used while payments were off, before the plan took its runs off it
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
