#include "ansekai/auth/plans.hpp"
#include "ansekai/billing/money.hpp"
#include "ansekai/billing/steps.hpp"
#include "ansekai/usage/brake.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>

using ansekai::billing::money::charge_outcome;
using ansekai::billing::money::counts_since;
using ansekai::billing::money::month_range;
using ansekai::billing::money::Outcome;
using ansekai::billing::money::owed_for_month;
using ansekai::billing::money::pay_oldest_first;
using ansekai::billing::money::plan_of_month;
using ansekai::billing::steps::Kept;
using ansekai::billing::steps::Paid;
using ansekai::billing::steps::Servers;
using ansekai::usage::Life;
using ansekai::usage::Told;
using ansekai::usage::Use;
namespace brake = ansekai::usage::brake;
namespace steps = ansekai::billing::steps;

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

    constexpr int64_t kMinute = 60 * 1000;
    constexpr int64_t kHour = 60 * kMinute;
    constexpr int64_t kMonth = 1764547200000; // December 2025 begins
    constexpr const char *kPaid = "production";

    // The rows of one account in one month, and a main that counts them. The database of a network in small: whoever is the main writes the same rows
    struct Bill
    {
        std::map<std::string, Kept> rows;
        std::map<std::string, int64_t> until;  // billing_servers
        std::map<std::string, int64_t> joined; // network_members
        std::optional<std::set<std::string>> counting;
        std::string here;
        int64_t now = kMonth;
        int64_t started = 0; // Payments run since then

        std::optional<Kept> row(const std::string &server) const
        {
            auto found = rows.find(server);

            return found == rows.end() ? std::nullopt : std::optional(found->second);
        }

        Servers servers() const
        {
            return {here, until, joined, {}, counting};
        }

        int64_t joined_of(const std::string &server) const
        {
            auto found = joined.find(server);

            return found == joined.end() ? 0 : found->second;
        }

        // One round of the main: every server says what it counted so far in the month, in runs
        void round(const std::map<std::string, double> &runs)
        {
            now += kMinute;

            Servers known = servers();
            Paid paid{kPaid, started, kMinute};

            // The rows of the release before come to the real name first
            if (auto unnamed = row(""); unnamed && steps::to_fold(*unnamed, joined_of(here)))
            {
                rows[here] = *steps::fold(row(here), unnamed, joined_of(here));
                rows[""] = steps::unnamed(rows[here]);
            }

            for (const auto &[server, count] : runs)
            {
                Told told{Use{.runs = count}, now, Life::Present, joined_of(server), true, {}};
                std::optional<Kept> before = server == here ? steps::fold(row(here), row(""), joined_of(here)) : row(server);
                steps::Step step = steps::step_of(known, server, before, told);

                if (step.more.any() && !step.late)
                {
                    rows[server] = steps::count(known, server, before, told, kMonth, paid);

                    if (server == here)
                    {
                        rows[""] = steps::unnamed(rows[server]);
                    }
                }
            }

            for (const auto &[server, count] : runs)
            {
                until[server] = now;

                if (counting)
                {
                    counting->insert(server);
                }
            }
        }

        // What 1.25.1 does in a round: it counts itself under the empty name, without a membership, and hears nobody
        void round_before(double runs)
        {
            now += kMinute;

            Kept kept = row("").value_or(Kept{.seen = {}, .seen_at = kMonth, .joined = 0});
            Use more = Use{.runs = runs}.above(kept.seen);

            if (more.any() && std::max(kept.seen_at, until.contains("") ? until.at("") : 0) >= started)
            {
                Use priced = kept.counted.contains(kPaid) ? ansekai::usage::use_from(kept.counted[kPaid]) : Use{};

                kept.counted[kPaid] = ansekai::usage::use_json(priced + more);
            }

            kept.seen = kept.seen.most(Use{.runs = runs});
            kept.seen_at = now;
            rows[""] = kept;
            until[""] = now;
        }

        // Every release sums all rows that have a price, whatever their name
        double runs() const
        {
            double sum = 0;

            for (const auto &[server, kept] : rows)
            {
                sum += kept.counted.contains(kPaid) ? ansekai::usage::use_from(kept.counted[kPaid]).runs : 0;
            }

            return sum;
        }
    };

    // A main and a node: 100 there, 30 here
    Bill bill_of_two()
    {
        Bill bill;

        bill.here = "main";
        bill.joined = {{"main", kMonth - 90 * 24 * kHour}, {"node", kMonth - 30 * 24 * kHour}};
        bill.counting = std::set<std::string>{"main", "node"};
        return bill;
    }

    // The writing moves to the other server, with the rows as they are, and back again
    void moves()
    {
        Bill bill = bill_of_two();

        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 130);
        ANSEKAI_CHECK(bill.rows.at("").counted.empty() && bill.rows.at("main").joined == bill.joined.at("main")); // Both say of which membership they are

        bill.here = "node";
        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 130);
        bill.round({{"main", 110}, {"node", 35}});
        ANSEKAI_CHECK(bill.runs() == 145);

        bill.here = "main";
        bill.round({{"main", 110}, {"node", 35}});
        ANSEKAI_CHECK(bill.runs() == 145);
        bill.round({{"main", 111}, {"node", 36}});
        ANSEKAI_CHECK(bill.runs() == 147);
    }

    // The rows of today stand under the empty name. They get the real one before anything moves
    void moves_from_the_release_before()
    {
        Bill bill = bill_of_two();

        bill.round_before(100);
        ANSEKAI_CHECK(bill.runs() == 100 && bill.rows.at("").joined == 0);
        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 130 && bill.rows.contains("main") && bill.rows.at("").counted.empty());

        // An account that did nothing since: its row moves all the same, nobody waits for its next use
        ANSEKAI_CHECK(!steps::to_fold(bill.rows.at(""), bill.joined.at("main")));

        bill.here = "node";
        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 130);
    }

    // The moment a server joined loses its fractions on the way to another main, or the list of the members is made anew there
    void moves_with_another_moment()
    {
        Bill bill = bill_of_two();

        bill.round({{"main", 100}, {"node", 30}});
        bill.here = "node";
        bill.joined["main"] += 1;
        bill.joined["node"] -= 1;
        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 130);

        // A second later is another membership: that server counts from nothing
        bill.joined["main"] = bill.now;
        bill.round({{"main", 5}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 135);

        // Its own numbers never begin again, whatever its own row in the list says
        bill.joined["node"] = bill.now;
        bill.round({{"main", 5}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 135);
        bill.round({{"main", 5}, {"node", 31}});
        ANSEKAI_CHECK(bill.runs() == 136);
    }

    void names()
    {
        // The main gets another name in the middle of the month
        Bill bill = bill_of_two();

        bill.round({{"main", 100}, {"node", 30}});

        auto rename = [&bill](const std::string &from, const std::string &to)
        {
            bill.rows[to] = steps::renamed(bill.rows.at(from), bill.row(to));
            bill.rows.erase(from);
            bill.until[to] = bill.until.at(from);
            bill.until.erase(from);
            bill.joined[to] = bill.joined.at(from);
            bill.joined.erase(from);
            bill.here = bill.here == from ? to : bill.here;
        };

        rename("main", "de-1");
        bill.round({{"de-1", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 130);
        bill.round({{"de-1", 104}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 134);

        // Without its row under the new name the whole month would come again, this is what the row is for
        Bill forgot = bill;

        forgot.here = "eu-1";
        forgot.joined["eu-1"] = forgot.joined.at("de-1");
        forgot.joined.erase("de-1");
        forgot.rows.erase("");
        forgot.round({{"eu-1", 104}, {"node", 30}});
        ANSEKAI_CHECK(forgot.runs() == 238);

        // Another server had the name before it and left, what it used stays on the bill
        bill.rows["eu-1"] = Kept{Use{.runs = 7}, bill.now, {{kPaid, ansekai::usage::use_json(Use{.runs = 7})}}, 0};
        ANSEKAI_CHECK(bill.runs() == 141);
        rename("de-1", "eu-1");
        ANSEKAI_CHECK(bill.runs() == 141);
        bill.round({{"eu-1", 104}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 141);
        bill.round({{"eu-1", 105}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 142);
    }

    // A server is back from a copy of its disk and tells less than it did: nothing counts until it is past what was seen, and nothing twice
    void old_copies()
    {
        Bill bill = bill_of_two();

        bill.round({{"main", 100}, {"node", 30}});

        for (double runs : {20.0, 25.0, 30.0})
        {
            bill.round({{"main", 100}, {"node", runs}});
            ANSEKAI_CHECK(bill.runs() == 130);
        }

        bill.round({{"main", 100}, {"node", 33}});
        ANSEKAI_CHECK(bill.runs() == 133);

        // Its old row once more, with the time it had then
        Servers servers = bill.servers();
        Told old{Use{.runs = 900}, bill.now - 5 * kMinute, Life::Present, bill.joined.at("node"), true, {}};

        ANSEKAI_CHECK(steps::step_of(servers, "node", bill.row("node"), old).late);
    }

    // The main goes back to the release before, which knows only the empty name, and comes again. As often as somebody likes
    void rollbacks()
    {
        Bill bill = bill_of_two();

        bill.round_before(100);
        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 130);
        bill.round({{"main", 104}, {"node", 30}});

        for (double runs : {104.0, 110.0, 120.0})
        {
            bill.round_before(runs);
            ANSEKAI_CHECK(bill.runs() == runs + 30);
        }

        bill.round({{"main", 120}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 150);
        bill.round({{"main", 121}, {"node", 32}});
        ANSEKAI_CHECK(bill.runs() == 153 && bill.rows.at("").counted.empty());
        bill.round_before(125);
        bill.round({{"main", 126}, {"node", 32}});
        ANSEKAI_CHECK(bill.runs() == 158);
    }

    // What accounts used on a node before anybody heard of it is seen and stays free, with payments that run for weeks already
    void first_days()
    {
        Bill bill = bill_of_two();

        bill.counting = std::set<std::string>{"main"};
        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 100 && bill.rows.at("node").seen.runs == 30);
        bill.round({{"main", 100}, {"node", 30}});
        ANSEKAI_CHECK(bill.runs() == 100);
        bill.round({{"main", 100}, {"node", 34}});
        ANSEKAI_CHECK(bill.runs() == 104);

        // Payments that start while a server is away: what it used until it told everything once is free, however late that comes
        Bill later = bill_of_two();

        later.round({{"main", 1}, {"node", 1}});
        later.started = later.now + 10 * kMinute;
        later.now = later.started;
        later.round({{"main", 10}});
        later.round({{"main", 11}});
        ANSEKAI_CHECK(later.runs() == 11 - 10 + 2); // The two of the first round had a price of the payments before
        later.now += kHour;
        later.round({{"main", 11}, {"node", 50}});
        ANSEKAI_CHECK(later.runs() == 3);
        later.round({{"main", 11}, {"node", 52}});
        ANSEKAI_CHECK(later.runs() == 5);
    }

    void brakes()
    {
        auto dollars = [](double amount) { return Use{.runs = amount * 5000000}; }; // Twenty cents for a million
        brake::Times times{.begin = kMonth, .end = kMonth + 31 * 24 * kHour, .heard = kMonth + 100 * kHour, .now = kMonth + 100 * kHour + kMinute};

        ANSEKAI_CHECK(std::abs(ansekai::usage::dollars_of(dollars(20)) - 20) < 0.0001);

        // What an account that did nothing lately may bring at once: a day of the rate and an hour of it. More waits
        ANSEKAI_CHECK(brake::look({}, dollars(24 * 20), times, 20).takes);
        ANSEKAI_CHECK(!brake::look({}, dollars(26 * 20), times, 20).takes);
        ANSEKAI_CHECK(brake::look({}, dollars(26 * 20), times, 40).takes);

        // Row after row it isn't more than that: the rate, and nothing for asking often
        std::optional<brake::Mark> mark;
        double told = 0;

        for (int row = 0; row < 24 * 60 * 2; row++) // A day, every half minute
        {
            times.now += kMinute / 2;
            times.heard = times.now - kMinute / 2;

            auto verdict = brake::look(mark, dollars(told + 5), times, 20);

            if (verdict.takes)
            {
                mark = verdict.mark;
                told += 5;
            }
        }

        ANSEKAI_CHECK(told >= 45 * 20 && told <= 50 * 20); // The day it had, the day that went by, and an hour

        // Less than before adds nothing, and neither does coming back to where it was
        auto less = brake::look(mark, dollars(told - 100), times, 20);

        ANSEKAI_CHECK(less.takes && less.dollars == 0 && less.mark.used_until == mark->used_until);
        ANSEKAI_CHECK(brake::look(less.mark, dollars(told), times, 20).dollars == 0);

        // A server that was away for ten days brings what it counted meanwhile
        brake::Times away{.begin = kMonth, .end = kMonth + 31 * 24 * kHour, .heard = kMonth + 24 * kHour, .now = kMonth + 11 * 24 * kHour};

        ANSEKAI_CHECK(brake::look({}, dollars(200 * 20), away, 20).takes && !brake::look({}, dollars(260 * 20), away, 20).takes);

        // To a month that is over nothing comes a day after its server told all of it
        brake::Times over{.begin = kMonth, .end = kMonth + 31 * 24 * kHour, .heard = kMonth + 33 * 24 * kHour, .now = kMonth + 33 * 24 * kHour + kMinute};

        ANSEKAI_CHECK(!brake::look({}, dollars(1), over, 20).takes);

        // A game that was made an hour ago had no whole month
        brake::Times young{.begin = kMonth + 200 * kHour, .end = kMonth + 31 * 24 * kHour, .heard = 0, .now = kMonth + 201 * kHour};

        ANSEKAI_CHECK(brake::look({}, dollars(39), young, 20).takes && !brake::look({}, dollars(41), young, 20).takes);

        // Numbers nobody can count to
        ANSEKAI_CHECK(!brake::look({}, Use{.read = 1e308, .downloads = 1e308, .runs = 1e308, .plugin_byte_seconds = 1e308}, times, 20).takes);

        // The admin let it through: twice the rate from there
        ANSEKAI_CHECK(brake::look(brake::Mark{.most = {}, .used_until = kMonth, .rate = 2}, dollars(26 * 20), times, 20).takes);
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
    moves();
    moves_from_the_release_before();
    moves_with_another_moment();
    names();
    old_copies();
    rollbacks();
    first_days();
    brakes();
    outcomes();
    std::puts("billing tests passed");
    return 0;
}
