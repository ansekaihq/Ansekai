#include "ansekai/usage/brake.hpp"

#include <algorithm>
#include <cmath>

/**
 * Usings
 */
using ansekai::usage::brake::Mark;
using ansekai::usage::brake::Verdict;

/**
 * Constants
 */
constexpr double kHour = 60 * 60 * 1000;
constexpr int64_t kAtOnce = 60 * 60 * 1000;     // An hour of the rate may come together, use comes in bursts
constexpr int64_t kSaved = 24 * 60 * 60 * 1000; // An account that did little lately has a day of it
constexpr double kMostHours = 24 * 365;         // Numbers without an end make no moment without one

/**
 * Look at new numbers
 */
Verdict ansekai::usage::brake::look(const std::optional<Mark> &before, const Use &told, const Times &times, double dollars_an_hour)
{
    Mark mark = before.value_or(Mark{.most = {}, .used_until = times.begin, .rate = 1});
    double dollars = ansekai::usage::dollars_of(told.above(mark.most));

    mark.most = mark.most.most(told);

    if (dollars <= 0)
    {
        return {true, mark, 0};
    }

    // Nothing is saved up from before the server was heard last, it had told all of it
    int64_t saved = times.heard == 0 ? times.begin : std::max(times.begin, std::min(times.now - kSaved, times.heard));
    double hours = std::isfinite(dollars) ? std::min(dollars / (dollars_an_hour * std::max(mark.rate, 1)), kMostHours) : kMostHours;
    int64_t until = std::max(mark.used_until, saved) + static_cast<int64_t>(std::ceil(hours * kHour));

    mark.used_until = until;

    return {until <= std::min(times.now, times.end) + kAtOnce, mark, dollars};
}
