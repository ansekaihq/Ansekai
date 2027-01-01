#include "ansekai/billing/catch_up.hpp"
#include "ansekai/office/rules.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using ansekai::billing::catch_up::Kept;
using ansekai::billing::catch_up::mark_of;
using ansekai::billing::catch_up::month_in;
using ansekai::billing::catch_up::paid_of;
using ansekai::billing::catch_up::same_charge;
using ansekai::billing::catch_up::words_of;
using ansekai::office::rules::compare_games;
using ansekai::office::rules::Game;
using ansekai::office::rules::heard_twice;
using ansekai::office::rules::Known;
using ansekai::office::rules::may_charge;
using ansekai::office::rules::may_send;
using ansekai::office::rules::newer;
using ansekai::office::rules::Paper;
using ansekai::office::rules::read_paper;
using ansekai::office::rules::Runs;
using ansekai::office::rules::Said;
using ansekai::office::rules::says_yes;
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
    json paper_json()
    {
        return {{"paper", "ansekai-office"}, {"network", "0a1b2c3d4e5f"}, {"name", "play.example.com"}, {"number", 3}, {"key", std::string(64, 'a')}, {"copyAt", 1767000000}, {"madeAt", 1767085200}};
    }

    void papers()
    {
        auto paper = read_paper(paper_json().dump());

        ANSEKAI_CHECK(paper && paper->number == 3 && paper->name == "play.example.com" && paper->network == "0a1b2c3d4e5f" && paper->copy_at == 1767000000);

        // The root key signs lists of release keys as well, and none of them is a paper
        ANSEKAI_CHECK(!read_paper(R"({"sequence": 7, "keys": [], "revoked": []})"));

        // Whatever is missing, odd or too high makes it no paper: a number near the end of all numbers would leave no way back
        const std::vector<std::pair<std::string, json>> odd = {{"paper", "other"}, {"network", ""}, {"name", nullptr}, {"number", 1}, {"number", 0}, {"number", -3}, {"number", 9e18}, {"number", "3"},
                                                               {"number", 9'000'000'000'000'000'000}, {"key", "abc"}, {"key", std::string(64, 'G')}, {"madeAt", 0}, {"madeAt", nullptr}};

        for (const auto &[field, value] : odd)
        {
            json bad = paper_json();

            bad[field] = value;
            ANSEKAI_CHECK(!read_paper(bad.dump()));
        }

        ANSEKAI_CHECK(!read_paper("") && !read_paper("[]") && !read_paper("null") && !read_paper("{"));
        ANSEKAI_CHECK(!read_paper(std::string(100, '[') + std::string(100, ']')));

        json long_one = paper_json();

        long_one["more"] = std::string(4096, 'x');
        ANSEKAI_CHECK(!read_paper(long_one.dump()));

        // The higher number counts, of two with one number the later one, and never both or none
        Paper three = *paper;
        Paper five = three;
        Paper again = three;

        five.number = 5;
        five.made_at -= 1000; // The clock of the owner went back
        again.made_at++;
        ANSEKAI_CHECK(newer(five, three) && !newer(three, five) && newer(again, three) && !newer(three, again) && !newer(three, three));
        again = three;
        again.key = std::string(64, 'b');
        ANSEKAI_CHECK(newer(again, three) != newer(three, again));
    }

    void two_machines()
    {
        constexpr int64_t kSilent = 180;

        // One main that restarts: each start names the ones before it, also one that no other server ever heard
        Runs runs;

        ANSEKAI_CHECK(!heard_twice(runs, "a", {}, 1000, kSilent));
        ANSEKAI_CHECK(!heard_twice(runs, "a", {}, 1060, kSilent));
        ANSEKAI_CHECK(!heard_twice(runs, "b", {"a"}, 1070, kSilent));
        ANSEKAI_CHECK(!heard_twice(runs, "d", {"c", "b", "a"}, 1080, kSilent));

        // A snapshot of its disk starts somewhere else. It looks like a restart, until the first one speaks again
        ANSEKAI_CHECK(!heard_twice(runs, "copy", {"d", "c", "b", "a"}, 1100, kSilent));
        ANSEKAI_CHECK(heard_twice(runs, "d", {"c", "b", "a"}, 1140, kSilent));
        ANSEKAI_CHECK(heard_twice(runs, "copy", {"d", "c", "b", "a"}, 1160, kSilent)); // Both hear of it
        ANSEKAI_CHECK(heard_twice(runs, "d", {"c", "b", "a"}, 1200, kSilent));

        // The copy is switched off: a while later the first one is alone again and goes on
        ANSEKAI_CHECK(heard_twice(runs, "d", {"c", "b", "a"}, 1300, kSilent));
        ANSEKAI_CHECK(heard_twice(runs, "d", {"c", "b", "a"}, 1345, kSilent));
        ANSEKAI_CHECK(!heard_twice(runs, "d", {"c", "b", "a"}, 1700, kSilent));
        ANSEKAI_CHECK(!heard_twice(runs, "d", {"c", "b", "a"}, 1760, kSilent));

        // A copy of an older snapshot doesn't know the start that runs now, so it is seen at once
        ANSEKAI_CHECK(heard_twice(runs, "old", {"b", "a"}, 1770, kSilent));

        // After a day without a word any start is the next one
        ANSEKAI_CHECK(!heard_twice(runs, "later", {}, 90000, kSilent));
    }

    void answers()
    {
        Said yes{.answered = true, .older = false, .proven = true, .twice = false, .number = 3};

        ANSEKAI_CHECK(says_yes(yes, 3) && says_yes(yes, 5));
        ANSEKAI_CHECK(!says_yes(yes, 1));                                  // It knows a higher number than the one that asks
        ANSEKAI_CHECK(says_yes({.answered = true, .older = true}, 3));     // A release that knows no numbers knows no other main either
        ANSEKAI_CHECK(!says_yes({}, 3));                                   // Silence is no yes

        Said liar = yes;

        liar.twice = true;
        ANSEKAI_CHECK(!says_yes(liar, 3));

        Said stranger = yes;

        stranger.proven = false;
        ANSEKAI_CHECK(!says_yes(stranger, 3));

        // One of two halves of a network that is cut in two charges, and never both: with four others two are not enough on either side
        ANSEKAI_CHECK(may_charge(0, 0) && may_charge(1, 1) && !may_charge(1, 0) && !may_charge(2, 1) && may_charge(3, 2) && !may_charge(4, 2) && may_charge(4, 3));

        for (int members = 1; members < 20; members++)
        {
            for (int here = 0; here <= members; here++)
            {
                ANSEKAI_CHECK(!(may_charge(members, here) && may_charge(members, members - here)));
            }
        }

        ANSEKAI_CHECK(may_send(0, 0) && may_send(4, 1) && !may_send(4, 0));
    }

    void games()
    {
        std::map<std::string, Known> here = {{"g1", {"k1", "fra", false}}, {"g2", {"k2", "main", false}}, {"g3", {"k3", "fra", true}}, {"g4", {"k4", "sg", false}}};

        // Made since the copy, deleted since the copy, and made and deleted since: only the first comes back
        auto games = compare_games(here, {{"fra", {{"g1", "k1", "u1", true}, {"n1", "x1", "u2", false}, {"n2", "x2", "u2", true}}}, {"sg", {{"g4", "k4", "u1", false}}}});

        ANSEKAI_CHECK(games.back == (std::map<std::string, std::string>{{"n1", "fra"}}));
        ANSEKAI_CHECK(games.deleted == (std::map<std::string, std::string>{{"g1", "fra"}}));
        ANSEKAI_CHECK(games.twice.empty() && games.missing.empty());

        // A server in wrong hands can't delete a game of another one, nor take one over
        games = compare_games(here, {{"sg", {{"g4", "k4", "u1", false}, {"g1", "k1", "u1", true}, {"g2", "k2", "evil", false}}}});
        ANSEKAI_CHECK(games.back.empty() && games.deleted.empty() && games.twice.empty());

        // Nor send the players of another game to itself: the key of a game that is here stays with it
        games = compare_games(here, {{"sg", {{"g4", "k4", "u1", false}, {"n9", "k2", "evil", false}}}});
        ANSEKAI_CHECK(games.back.empty() && games.twice == (std::set<std::string>{"n9"}));

        // An id or a key that two of them claim is nobody's, whoever is asked first
        for (bool turned : {false, true})
        {
            std::string first = turned ? "sg" : "fra";
            std::string second = turned ? "fra" : "sg";

            games = compare_games({}, {{first, {{"n1", "x1", "u2", false}}}, {second, {{"n1", "x1", "evil", false}}}});
            ANSEKAI_CHECK(games.back.empty() && games.twice.contains("n1"));
            games = compare_games({}, {{first, {{"n1", "x1", "u2", false}}}, {second, {{"n7", "x1", "evil", false}}}});
            ANSEKAI_CHECK(games.back.empty() && games.twice == (std::set<std::string>{"n1", "n7"}));
        }

        // One that is older than the copy and isn't in it was taken away here, like with an account its owner closed. It stays away, also when its server doesn't say
        // how old it is
        games = compare_games(here, {{"fra", {{"g1", "k1", "u1", false, 900}, {"n1", "x1", "u2", false, 2000}, {"n2", "x2", "u3", false, 900}, {"n3", "x3", "u3", false}}}}, 1000);
        ANSEKAI_CHECK(games.back == (std::map<std::string, std::string>{{"n1", "fra"}}) && games.deleted.empty());
        ANSEKAI_CHECK(games.before == (std::map<std::string, std::string>{{"n2", "fra"}, {"n3", "fra"}}));

        // A server that came out of an older copy than the main lacks a game
        games = compare_games(here, {{"fra", {}}});
        ANSEKAI_CHECK(games.missing == (std::map<std::string, std::string>{{"g1", "fra"}}));
    }

    json charge(const std::string &id, const std::string &words, int64_t cents, const json &mark = nullptr, const std::string &status = "completed")
    {
        json price = {{"description", words}, {"unit_price", {{"amount", std::to_string(cents)}, {"currency_code", "USD"}}}};

        if (!mark.is_null())
        {
            price["custom_data"] = mark;
        }

        return {{"id", id}, {"status", status}, {"origin", "subscription_charge"}, {"subscription_id", "sub_1"}, {"customer_id", "ctm_1"}, {"created_at", "2026-12-30T10:00:00Z"},
                {"items", {{{"quantity", 1}, {"price", price}}}}, {"details", {{"totals", {{"subtotal", std::to_string(cents)}}}}}};
    }

    void payments()
    {
        // The words of a line say its month, whatever the plan is called
        ANSEKAI_CHECK(month_in(words_of("Studio", "2026-12")) == "2026-12" && month_in(words_of("May 2020", "2027-01")) == "2027-01");
        ANSEKAI_CHECK(month_in("Use above the Studio plan in Smarch 2026").empty() && month_in("").empty() && month_in("2026").empty() && month_in("December 20x6").empty());

        auto paid = paid_of(charge("txn_1", words_of("Studio", "2026-12"), 700));

        ANSEKAI_CHECK(paid && paid->cents == 700 && paid->months == (std::map<std::string, int64_t>{{"2026-12", 700}}) && !paid->charge && paid->office == 1);

        // Two months in one charge, with the number of it
        json two = charge("txn_2", words_of("Studio", "2026-11"), 300, mark_of(57, 3, "2026-11"));

        two["items"].push_back(charge("", words_of("Studio", "2026-12"), 450, mark_of(57, 3, "2026-12"))["items"][0]);
        paid = paid_of(two);
        ANSEKAI_CHECK(paid && paid->cents == 750 && paid->months.size() == 2 && paid->months.at("2026-11") == 300 && paid->charge == 57 && paid->office == 3);

        // A line nobody can read: it was paid, but for what is for a person to say
        paid = paid_of(charge("txn_3", "Something else", 900));
        ANSEKAI_CHECK(paid && paid->months.empty() && paid->cents == 900);

        // One that never took money is no payment, one that is still collected is
        ANSEKAI_CHECK(!paid_of(charge("txn_4", words_of("Studio", "2026-12"), 700, nullptr, "canceled")));
        ANSEKAI_CHECK(paid_of(charge("txn_5", words_of("Studio", "2026-12"), 700, nullptr, "past_due")).has_value());

        json renewal = charge("txn_6", "Studio", 1200);

        renewal["origin"] = "subscription_recurring";
        ANSEKAI_CHECK(!paid_of(renewal) && !paid_of(nullptr) && !paid_of(json::array()));

        // Which charge it is. The copy has 57, that was sent after it, and 58 of the same amount that wasn't
        std::vector<Kept> charges = {{55, "sub_1", "txn_0", "charged", 750, 1}, {57, "", "", "waiting", 750, 1}, {58, "sub_1", "", "failed", 750, 1}};

        ANSEKAI_CHECK(same_charge(charges, *paid_of(two)) == 57);

        // One made after the copy is none of them, although the amount fits
        json later = charge("txn_7", words_of("Studio", "2026-12"), 750, mark_of(60, 1, "2026-12"));

        ANSEKAI_CHECK(!same_charge(charges, *paid_of(later)));

        // Without a number the oldest of that amount without a payment is meant
        ANSEKAI_CHECK(same_charge(charges, *paid_of(charge("txn_8", words_of("Studio", "2026-12"), 750))) == 57);
        ANSEKAI_CHECK(!same_charge(charges, *paid_of(charge("txn_9", words_of("Studio", "2026-12"), 751))));

        // The number of another charge, after a database that was put back by hand counted anew
        ANSEKAI_CHECK(!same_charge(charges, *paid_of(charge("txn_10", words_of("Studio", "2026-12"), 100, mark_of(57, 1, "2026-12")))));
    }
} // namespace

int main()
{
    papers();
    two_machines();
    answers();
    games();
    payments();
    std::puts("ok");
}
