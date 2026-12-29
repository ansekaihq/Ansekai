#include "ansekai/auth/plans.hpp"

#include <algorithm>
#include <array>
#include <atomic>

/**
 * Usings
 */
using ansekai::auth::Plan;

/**
 * Constants
 */
constexpr int64_t kMegabyte = 1000 * 1000;
constexpr int64_t kGigabyte = 1000 * kMegabyte;
constexpr int64_t kMillion = 1000 * 1000;

constexpr std::array<Plan, 3> kPlans = {{
    {"solo", 1, kGigabyte, 1, 5, 50, kMillion, 50 * kMegabyte, kMegabyte, 50 * kMegabyte, 0, 8, 5, 500, 1, 200, 1, 0},
    {"studio", 5, 50 * kGigabyte, 5, 20, 200, 10 * kMillion, kGigabyte, 32 * kMegabyte, 500 * kMegabyte, 49, 32, 100, 2000, 3, 2000, 5, 1000},
    {"live", std::nullopt, 500 * kGigabyte, 20, 60, 1000, 100 * kMillion, 5 * kGigabyte, 256 * kMegabyte, 5 * kGigabyte, 299, 128, 1000, 4000, 10, 7500, std::nullopt, 10000},
}};

// No limit that matters on a server of one owner, the numbers only keep the arithmetic away from overflows
constexpr Plan kUnlimitedPlan = {ansekai::auth::kUnlimited, std::nullopt, 1000 * 1000 * kGigabyte, 100, 60, 1000, 1000 * 1000 * kMillion, 50 * kGigabyte, 256 * kMegabyte,
                                 1000 * kGigabyte, 0, 128, 10000, 4000, 100, 0, std::nullopt, 10000};

std::atomic<bool> unlimited_for_everyone = false;

/**
 * Get a plan by its id
 */
std::optional<Plan> ansekai::auth::find_plan(std::string_view id)
{
    // A node hears unlimited as the plan of the account, the main has it for everyone
    if (unlimited_for_everyone || id == kUnlimited)
    {
        return kUnlimitedPlan;
    }

    auto plan = std::ranges::find(kPlans, id, &Plan::id);

    if (plan == kPlans.end())
    {
        return std::nullopt;
    }

    return *plan;
}

/**
 * Can an account pick this plan by itself
 */
bool ansekai::auth::choosable_plan(std::string_view id)
{
    return std::ranges::contains(kPlans, id, &Plan::id);
}

/**
 * Give everyone the unlimited plan or stop it
 */
void ansekai::auth::set_everyone_unlimited(bool unlimited)
{
    unlimited_for_everyone = unlimited;
}

bool ansekai::auth::everyone_unlimited()
{
    return unlimited_for_everyone;
}
