#include "ansekai/auth/plans.hpp"
#include "ansekai/game_mail/accounts.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <tuple>
#include <vector>

using ansekai::auth::Plan;
using json = nlohmann::json;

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
    // Before the database was read the three plans of the build stand there
    void plans_of_the_build()
    {
        auto plans = ansekai::auth::all_plans();

        ANSEKAI_CHECK(plans.size() == 3 && plans[0].id == "solo" && plans[1].id == "studio" && plans[2].id == "live");
        ANSEKAI_CHECK(plans[0].cents == 0 && plans[1].cents == 4900 && plans[2].cents == 29900 && plans[1].featured && !plans[0].featured && !plans[2].featured);
        ANSEKAI_CHECK(plans[0].game_limit == 1 && plans[1].game_limit == 5 && !plans[2].game_limit && plans[2].max_loops == 20 && plans[1].room_budget_ms == 2000);
        ANSEKAI_CHECK(ansekai::auth::sold_plans().size() == 3 && ansekai::auth::living_plans().size() == 3);
    }

    void unknown_ids()
    {
        ANSEKAI_CHECK(!ansekai::auth::find_plan("indie") && !ansekai::auth::plan_row("unlimited") && ansekai::auth::find_plan("unlimited")->max_loops == 100);
        ANSEKAI_CHECK(ansekai::auth::plan_or_free("indie").id == "solo" && ansekai::auth::plan_or_free("").max_loops == 1 && ansekai::auth::plan_or_free("live").id == "live");
        ANSEKAI_CHECK(!ansekai::auth::choosable_plan("indie") && !ansekai::auth::choosable_plan("unlimited") && !ansekai::auth::sellable_plan("unlimited") && ansekai::auth::sellable_plan("solo"));
        ANSEKAI_CHECK(!ansekai::auth::paid_plan("solo") && !ansekai::auth::paid_plan("unlimited") && !ansekai::auth::paid_plan("indie") && ansekai::auth::paid_plan("studio"));

        // A name comes from the table and never out of an id
        ANSEKAI_CHECK(ansekai::auth::plan_label("studio") == "Studio" && ansekai::auth::plan_label("unlimited") == "Unlimited" && ansekai::auth::plan_label("indie-plus") == "indie-plus" &&
                      ansekai::auth::plan_label("").empty());
    }

    void ranks()
    {
        using ansekai::auth::plan_rank;

        ANSEKAI_CHECK(plan_rank("solo") < plan_rank("studio") && plan_rank("studio") < plan_rank("live") && plan_rank("indie") < plan_rank("solo"));
    }

    // Stopped and deleted plans, and one more with the price of Studio
    void plans_of_the_admin()
    {
        auto before = ansekai::auth::all_plans();
        Plan indie = before[1];

        indie.id = "indie";
        indie.name = "Indie+";
        ansekai::auth::set_plans({before[2], indie, before[0], before[1]});

        auto ids = [](const std::vector<Plan> &plans) {
            std::string all;

            for (const Plan &plan : plans)
            {
                all += plan.id + " ";
            }

            return all;
        };

        // By price, and by id where that is the same
        ANSEKAI_CHECK(ids(ansekai::auth::all_plans()) == "solo indie studio live " && ansekai::auth::plan_rank("indie") < ansekai::auth::plan_rank("studio"));
        ANSEKAI_CHECK(ansekai::auth::plan_label("indie") == "Indie+" && ansekai::auth::plan_json(indie)["sold"] == true && !ansekai::auth::part_of_the_build("indie"));

        indie.stopped = 1;
        ansekai::auth::set_plans({before[0], before[1], before[2], indie});
        ANSEKAI_CHECK(ids(ansekai::auth::living_plans()) == "solo indie studio live " && ids(ansekai::auth::sold_plans()) == "solo studio live ");
        ANSEKAI_CHECK(ansekai::auth::choosable_plan("indie") && !ansekai::auth::sellable_plan("indie") && ansekai::auth::plan_json(indie)["sold"] == false);

        indie.deleted = 2;
        ansekai::auth::set_plans({before[0], before[1], before[2], indie});
        ANSEKAI_CHECK(ids(ansekai::auth::living_plans()) == "solo studio live " && ids(ansekai::auth::all_plans()) == "solo indie studio live ");
        ANSEKAI_CHECK(!ansekai::auth::choosable_plan("indie") && !ansekai::auth::sellable_plan("indie") && ansekai::auth::find_plan("indie")->max_loops == 5 &&
                      ansekai::auth::plan_label("indie") == "Indie+" && ansekai::auth::plan_rank("indie") > ansekai::auth::plan_rank("solo"));

        // Solo is there whatever the database says
        ansekai::auth::set_plans({});
        ANSEKAI_CHECK(ids(ansekai::auth::all_plans()) == "solo ");
        ansekai::auth::set_plans(before);
    }

    // One field of Studio changed, what the check says about it
    std::string wrong_field(const char *name, const json &value)
    {
        Plan studio = *ansekai::auth::plan_row("studio");
        json limits = ansekai::auth::plan_json(studio)["limits"];
        json budgets = ansekai::auth::budgets_json(studio);
        Plan read;

        (limits.contains(name) ? limits : budgets)[name] = value;

        return ansekai::auth::check_limits(limits, budgets, read);
    }

    void ranges()
    {
        // What the check reads is what was written, for the plans of the build too
        for (const Plan &plan : ansekai::auth::all_plans())
        {
            Plan read;

            ANSEKAI_CHECK(ansekai::auth::check_limits(ansekai::auth::plan_json(plan)["limits"], ansekai::auth::budgets_json(plan), read).empty());
            ANSEKAI_CHECK(ansekai::auth::plan_json(read)["limits"] == ansekai::auth::plan_json(plan)["limits"] && ansekai::auth::budgets_json(read) == ansekai::auth::budgets_json(plan));
        }

        // The least and the most of each field, and one step further. A storage of a petabyte has room for the largest file and cache
        const std::vector<std::tuple<const char *, int64_t, int64_t>> fields = {{"games", 1, 1000}, {"storageBytes", 1000000000, 1000000000000000}, {"loops", 1, 50}, {"tickRate", 1, 60}, {"runs", 1000000, 1000000000000},
                                                                               {"maxFileBytes", 1000000, 50000000000}, {"cacheMemoryBytes", 1000000, 256000000}, {"cacheDiskBytes", 1000000, 50000000000},
                                                                               {"rooms", 1, 10000}, {"roomTickRate", 1, 128}, {"roomRegions", 1, 100}, {"includedCents", 200, 1000000}, {"mailAccounts", 1, 100},
                                                                               {"mailsADay", 0, 10000}, {"loopMs", 10, 1000}, {"roomMs", 100, 4000}};

        for (const auto &[name, least, most] : fields)
        {
            ANSEKAI_CHECK(wrong_field(name, least).empty() && wrong_field(name, most).empty() && wrong_field(name, most + 1) == name);

            // The storage of this one is smaller than its largest file before it is smaller than a megabyte
            ANSEKAI_CHECK(!wrong_field(name, least - 1).empty());

            for (const json &nothing : {json("5"), json(1.5), json(true), json::array({1}), json(uint64_t{1} << 63)})
            {
                ANSEKAI_CHECK(wrong_field(name, nothing) == name);
            }
        }

        // Only these two know no limit
        ANSEKAI_CHECK(wrong_field("games", nullptr).empty() && wrong_field("mailAccounts", nullptr).empty() && wrong_field("loops", nullptr) == "loops");
        ANSEKAI_CHECK(wrong_field("roomTickRate", 24) == "roomTickRate" && wrong_field("cacheDiskBytes", 50000000001) == "cacheDiskBytes");

        Plan read;

        ANSEKAI_CHECK(ansekai::auth::check_limits(json(), json(), read) == "games" && ansekai::auth::check_limits(json::array(), json::object(), read) == "games");
    }

    // While everybody is unlimited the limits change and the table doesn't
    void everybody_unlimited()
    {
        ansekai::auth::set_everyone_unlimited(true);

        ANSEKAI_CHECK(ansekai::auth::find_plan("solo")->id == "unlimited" && ansekai::auth::plan_or_free("indie").id == "unlimited");
        ANSEKAI_CHECK(ansekai::auth::plan_row("solo")->max_loops == 1 && ansekai::auth::all_plans().size() == 3 && ansekai::auth::paid_plan("live") &&
                      ansekai::auth::plan_rank("studio") < ansekai::auth::plan_rank("live") && ansekai::game_mail::most_accounts("solo") == 100);

        ansekai::auth::set_everyone_unlimited(false);

        ANSEKAI_CHECK(ansekai::auth::find_plan("solo")->id == "solo" && ansekai::game_mail::most_accounts("solo") == 1 && ansekai::game_mail::most_accounts("indie") == 0);
    }
} // namespace

int main()
{
    plans_of_the_build();
    unknown_ids();
    ranks();
    plans_of_the_admin();
    ranges();
    everybody_unlimited();
    std::puts("plans tests passed");
    return 0;
}
