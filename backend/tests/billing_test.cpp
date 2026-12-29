#include "ansekai/auth/plans.hpp"
#include "ansekai/billing/money.hpp"

#include <cstdio>
#include <cstdlib>

using ansekai::billing::money::charge_outcome;
using ansekai::billing::money::counts_since;
using ansekai::billing::money::month_range;
using ansekai::billing::money::Outcome;
using ansekai::billing::money::owed_for_month;
using ansekai::billing::money::pay_oldest_first;
using ansekai::billing::money::plan_of_month;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    void owed_months()
    {
        ANSEKAI_CHECK(owed_for_month(1500, 2000, 10000, 0) == 0);    // Inside the credit
        ANSEKAI_CHECK(owed_for_month(2500, 2000, 10000, 0) == 500);  // Above it
        ANSEKAI_CHECK(owed_for_month(9000, 2000, 1000, 0) == 1000);  // Never more than the limit
        ANSEKAI_CHECK(owed_for_month(2500, 2000, 10000, 300) == 200); // Less what was charged
        ANSEKAI_CHECK(owed_for_month(2500, 2000, 10000, 900) == 0);  // A charge above it owes nothing back
        ANSEKAI_CHECK(owed_for_month(2500, 2000, 0, 0) == 0);        // No limit set, nothing above the plan
    }

    void plans_of_months()
    {
        // A month that began on Live and moved to Solo keeps the credit of Live
        ANSEKAI_CHECK(plan_of_month({"live", "solo"}, "solo") == "live");
        ANSEKAI_CHECK(plan_of_month({"solo", "studio"}, "studio") == "studio");
        ANSEKAI_CHECK(plan_of_month({"studio"}, "solo") == "studio");
        ANSEKAI_CHECK(plan_of_month({"solo", "unlimited"}, "solo") == "unlimited");
        ANSEKAI_CHECK(plan_of_month({}, "live") == "live");          // No history, the plan of now
        ANSEKAI_CHECK(plan_of_month({"nonsense"}, "solo") == "solo"); // Only plans that exist
    }

    void plans_with_the_same_credit()
    {
        auto plans = ansekai::auth::all_plans();
        ansekai::auth::Plan indie = *ansekai::auth::plan_row("solo");
        ansekai::auth::Plan team = *ansekai::auth::plan_row("studio");
        ansekai::auth::Plan twin = team;

        indie.id = "indie";
        indie.cents = 900;
        team.id = "team";
        team.included_runs *= 2;
        twin.id = "twin";
        plans.insert(plans.end(), {indie, team, twin});
        ansekai::auth::set_plans(plans);

        // Who paid for a plan with the credit of Solo isn't billed as Solo, whichever row the database gives first
        ANSEKAI_CHECK(plan_of_month({"solo", "indie"}, "solo") == "indie" && plan_of_month({"indie", "solo"}, "solo") == "indie");
        ANSEKAI_CHECK(plan_of_month({"studio", "team"}, "solo") == "team" && plan_of_month({"team", "studio"}, "solo") == "team");
        ANSEKAI_CHECK(plan_of_month({"studio", "twin"}, "solo") == "twin" && plan_of_month({"twin", "studio"}, "solo") == "twin");
        ANSEKAI_CHECK(plan_of_month({"live", "team", "nonsense"}, "solo") == "live");

        // A plan nobody has any more still counts for the months it was there
        plans[3].stopped = plans[3].deleted = 1;
        ansekai::auth::set_plans(plans);
        ANSEKAI_CHECK(plan_of_month({"solo", "indie"}, "solo") == "indie" && !ansekai::auth::choosable_plan("indie") && ansekai::auth::plan_label("indie") == "Solo");
    }

    void spans()
    {
        ANSEKAI_CHECK(counts_since(0, 60000, 0));             // Payments that ran before anybody kept when
        ANSEKAI_CHECK(!counts_since(1000000, 60000, 900000)); // The server told last before payments started, what is new may be from then
        ANSEKAI_CHECK(!counts_since(1000000, 60000, 1000000));
        ANSEKAI_CHECK(!counts_since(1000000, 60000, 1059999)); // Its clock may be ahead
        ANSEKAI_CHECK(counts_since(1000000, 60000, 1060000));
        ANSEKAI_CHECK(counts_since(1000000, 0, 1000000)); // This server knows its own clock
    }

    void ranges()
    {
        auto december = month_range("2026-12");
        auto february = month_range("2026-02");

        ANSEKAI_CHECK(december.first == "2026-12-01T00:00:00Z" && december.second == "2027-01-01T00:00:00Z");
        ANSEKAI_CHECK(february.first == "2026-02-01T00:00:00Z" && february.second == "2026-03-01T00:00:00Z");
    }

    void balances()
    {
        std::map<std::string, int64_t> owed = {{"2026-12", 500}, {"2026-10", 300}, {"2026-11", 400}};

        // The oldest month first, then the next, the rest stays owed
        ANSEKAI_CHECK((pay_oldest_first(owed, 500) == std::map<std::string, int64_t>{{"2026-10", 300}, {"2026-11", 200}}));
        ANSEKAI_CHECK((pay_oldest_first(owed, 5000) == owed));
        ANSEKAI_CHECK(pay_oldest_first(owed, 0).empty());
        ANSEKAI_CHECK(pay_oldest_first(owed, -200).empty()); // A balance under zero pays nothing
    }

    void outcomes()
    {
        ANSEKAI_CHECK(charge_outcome(201) == Outcome::Charged);
        ANSEKAI_CHECK(charge_outcome(200) == Outcome::Charged);
        // No answer, a time out or a failure of Paddle may still have charged: it isn't sent again blindly
        ANSEKAI_CHECK(charge_outcome(0) == Outcome::Unknown);
        ANSEKAI_CHECK(charge_outcome(408) == Outcome::Unknown);
        ANSEKAI_CHECK(charge_outcome(502) == Outcome::Unknown);
        // Paddle answered and refused, nothing happened
        ANSEKAI_CHECK(charge_outcome(400) == Outcome::Refused);
        ANSEKAI_CHECK(charge_outcome(429) == Outcome::Refused);
    }
} // namespace

int main()
{
    owed_months();
    plans_of_months();
    plans_with_the_same_credit();
    spans();
    ranges();
    balances();
    outcomes();
    std::puts("billing tests passed");
    return 0;
}
