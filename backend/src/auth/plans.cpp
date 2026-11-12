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
constexpr int64_t kMillion = 1000 * 1000;

constexpr std::array<Plan, 3> kPlans = {{
    {"solo", 1, kGigabyte, 1, 5, 50, kMillion, 50 * kMegabyte, kMegabyte, 50 * kMegabyte, 0},
    {"studio", 5, 50 * kGigabyte, 5, 20, 200, 10 * kMillion, kGigabyte, 32 * kMegabyte, 500 * kMegabyte, 49},
    {"live", std::nullopt, 500 * kGigabyte, 20, 60, 1000, 100 * kMillion, 5 * kGigabyte, 256 * kMegabyte, 5 * kGigabyte, 299},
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
