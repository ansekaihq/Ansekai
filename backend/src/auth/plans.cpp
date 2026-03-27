#include "anteiku/auth/plans.hpp"

#include <algorithm>
#include <array>

/**
 * Usings
 */
using anteiku::auth::Plan;

/**
 * Constants
 */
constexpr int64_t kMegabyte = 1000 * 1000;
constexpr int64_t kGigabyte = 1000 * kMegabyte;

constexpr std::array<Plan, 3> kPlans = {{
    {"solo", 1, 100 * kMegabyte},
    {"studio", 5, kGigabyte},
    {"live", std::nullopt, 10 * kGigabyte},
}};

/**
 * Get a plan by its id
 */
std::optional<Plan> anteiku::auth::find_plan(std::string_view id)
{
    auto plan = std::ranges::find(kPlans, id, &Plan::id);

    if (plan == kPlans.end())
    {
        return std::nullopt;
    }

    return *plan;
}
