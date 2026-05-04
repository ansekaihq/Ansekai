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
constexpr std::array<Plan, 3> kPlans = {{
    {"solo", 1},
    {"studio", 5},
    {"live", std::nullopt},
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
