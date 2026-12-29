#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

// The sums of billing without the database, so each rule has a test of its own
namespace ansekai::billing::money
{
    // What a month of use owes above its plan: the use above the credit, at most the limit, less what was charged for it already
    int64_t owed_for_month(int64_t used_cents, int64_t included_cents, int64_t limit_cents, int64_t charged_cents);

    // The plan whose credit counts for a month: the one with the most credit of the plans the account had in it,
    // so a month that began on a dearer plan isn't charged against a cheaper one taken later; without any, the plan of now.
    // Plans with the same credit go by their runs, then by their price
    std::string plan_of_month(const std::vector<std::string> &plans, const std::string &now);

    // The first moment of a month written YYYY-MM and of the one after it, as UTC timestamps PostgreSQL reads
    std::pair<std::string, std::string> month_range(const std::string &month);

    // A balance pays the oldest months first, gives what it pays of each month
    std::map<std::string, int64_t> pay_oldest_first(const std::map<std::string, int64_t> &owed, int64_t balance);

    // Has what a server counted since a moment a price: only when payments ran all that time. They started at the first moment, 0 for before anybody kept it, and
    // a server counts from a margin after it. All in milliseconds
    bool counts_since(int64_t started, int64_t margin, int64_t since);

    // What became of a charge Paddle was asked for
    enum class Outcome
    {
        Charged,
        Refused, // Paddle answered and charged nothing, it can be asked again
        Unknown  // No answer, or one that doesn't say: Paddle has no idempotency keys, so it may have charged
    };

    Outcome charge_outcome(long status);
} // namespace ansekai::billing::money
