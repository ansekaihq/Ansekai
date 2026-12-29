#include "ansekai/billing/money.hpp"

#include "ansekai/auth/plans.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <tuple>

/**
 * What a month owes
 */
int64_t ansekai::billing::money::owed_for_month(int64_t used_cents, int64_t included_cents, int64_t limit_cents, int64_t charged_cents)
{
    return std::max<int64_t>(std::min(std::max<int64_t>(used_cents - included_cents, 0), limit_cents) - charged_cents, 0);
}

/**
 * The plan of a month
 */
std::string ansekai::billing::money::plan_of_month(const std::vector<std::string> &plans, const std::string &now)
{
    std::string best;
    auto weight = [](const auth::Plan &plan) { return std::tuple(plan.included_cents, plan.included_runs, plan.cents, plan.id); };
    std::optional<decltype(weight(auth::Plan()))> most;

    for (const std::string &plan : plans)
    {
        auto found = ansekai::auth::find_plan(plan);

        // The unlimited plan pays for everything, a month that had it owes nothing
        if (found && found->id == ansekai::auth::kUnlimited)
        {
            return plan;
        }

        // Two with the same credit give the same bill whatever order their rows come in: the one with more runs, then the dearer one
        if (found && (!most || weight(*found) > *most))
        {
            best = plan;
            most = weight(*found);
        }
    }

    return best.empty() ? now : best;
}

/**
 * The bounds of a month
 */
std::pair<std::string, std::string> ansekai::billing::money::month_range(const std::string &month)
{
    int year = std::stoi(month.substr(0, 4));
    int number = std::stoi(month.substr(5, 2));
    int next_year = number == 12 ? year + 1 : year;
    int next = number == 12 ? 1 : number + 1;

    return {std::format("{:04}-{:02}-01T00:00:00Z", year, number), std::format("{:04}-{:02}-01T00:00:00Z", next_year, next)};
}

/**
 * A balance pays the oldest months first
 */
std::map<std::string, int64_t> ansekai::billing::money::pay_oldest_first(const std::map<std::string, int64_t> &owed, int64_t balance)
{
    std::map<std::string, int64_t> paid;
    int64_t left = std::max<int64_t>(balance, 0);

    // YYYY-MM sorts by time, the map goes from the oldest
    for (const auto &[month, part] : owed)
    {
        int64_t take = std::min(part, left);

        if (take > 0)
        {
            paid[month] = take;
            left -= take;
        }
    }

    return paid;
}

/**
 * Did payments run since a moment
 */
bool ansekai::billing::money::counts_since(int64_t started, int64_t margin, int64_t since)
{
    return started == 0 || since >= started + margin;
}

/**
 * What became of a charge
 */
ansekai::billing::money::Outcome ansekai::billing::money::charge_outcome(long status)
{
    if (status == 200 || status == 201)
    {
        return Outcome::Charged;
    }

    // Nothing came back, the time ran out or Paddle broke on the way: the charge may have happened
    if (status == 0 || status == 408 || status >= 500)
    {
        return Outcome::Unknown;
    }

    return Outcome::Refused;
}
