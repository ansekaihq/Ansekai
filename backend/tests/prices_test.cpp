#include "ansekai/auth/plans.hpp"
#include "ansekai/billing/prices.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace prices = ansekai::billing::prices;
using ansekai::auth::Plan;
using prices::Book;
using prices::Price;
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
    constexpr int64_t kNow = 1'800'000'000;
    constexpr int64_t kDay = 24 * 3600;

    Price price(const std::string &plan, const std::string &interval, const std::string &id, const std::string &again = "", int64_t replaced_at = 0)
    {
        return {.plan = plan, .interval = interval, .id = id, .again = again, .replaced_at = replaced_at};
    }

    // Studio and Live as they are, one plan that was stopped some time before kNow and one that is gone
    void set_plans(int64_t stopped_for)
    {
        auto plans = ansekai::auth::all_plans();

        std::erase_if(plans, [](const Plan &plan) { return !ansekai::auth::part_of_the_build(plan.id); });

        for (const char *id : {"indie", "gone"})
        {
            Plan plan = *ansekai::auth::plan_row("studio");

            plan.id = id;
            plan.cents = 900;
            plan.stopped = kNow - stopped_for;
            plans.push_back(plan);
        }

        plans.back().deleted = kNow - 1;
        ansekai::auth::set_plans(plans);
    }

    void reads_what_is_kept()
    {
        // As a release before the amounts wrote it, with entries that are no prices
        json stored = json::parse(R"({"sandbox": {"sell": [{"plan": "studio", "interval": "month", "id": "pri_a", "again": "pri_b"}, {"plan": "studio"}, 5, {"plan": "live", "interval": "month", "id": "price"}],
                                                  "old": [{"plan": "live", "interval": "year", "id": "pri_c", "again": "", "replacedAt": 7}]}, "production": 3})");
        Book book = prices::book_from(stored, "sandbox");

        ANSEKAI_CHECK(book.sell.size() == 1 && book.sell[0].id == "pri_a" && book.sell[0].again == "pri_b" && !book.sell[0].cents && !book.sell[0].trial && !book.imported);
        ANSEKAI_CHECK(book.old.size() == 1 && book.old[0].replaced_at == 7);
        ANSEKAI_CHECK(prices::book_from(stored, "production").sell.empty() && prices::book_from(json(nullptr), "sandbox").old.empty() && prices::book_from(json::parse("[1]"), "sandbox").sell.empty());

        // Written and read again it is the same, the other environment isn't touched
        book.sell[0].cents = 4900;
        book.sell[0].currency = "USD";
        book.sell[0].trial = prices::Trial{"day", 14};
        book.imported = true;
        prices::put_book(stored, "sandbox", book);

        Book again = prices::book_from(stored, "sandbox");

        ANSEKAI_CHECK(again.imported && again.sell[0].cents == 4900 && again.sell[0].currency == "USD" && again.sell[0].trial == book.sell[0].trial && again.old[0].replaced_at == 7);
        ANSEKAI_CHECK(stored["production"] == 3 && !stored["sandbox"]["old"][0].contains("cents"));
        ANSEKAI_CHECK(prices::offers(again.sell) == json::parse(R"({"studio": {"month": {"cents": 4900, "currency": "USD", "trial": {"interval": "day", "frequency": 14}}}})") && prices::offers(again.old).empty());
    }

    void reads_prices_of_paddle()
    {
        auto read = prices::listed(json::parse(R"({"id": "pri_a", "description": "Monthly", "status": "active", "unit_price": {"amount": "4950", "currency_code": "USD"},
                                                   "billing_cycle": {"interval": "month", "frequency": 1}, "trial_period": {"interval": "day", "frequency": 14}, "product": {"name": "Studio"}})"));

        ANSEKAI_CHECK(read.id == "pri_a" && read.name == "Studio · Monthly" && read.cents == 4950 && read.currency == "USD" && read.interval == "month" && read.frequency == 1 && read.active);
        ANSEKAI_CHECK(read.trial && read.trial->interval == "day" && read.trial->frequency == 14);

        // Nothing of what comes from outside throws, whatever is missing or of another kind
        for (const char *text : {"null", "{}", "[]", R"({"unit_price": 5, "billing_cycle": [], "trial_period": {"frequency": "14"}, "product": "x", "status": 1})", R"({"unit_price": {"amount": "-5"}})",
                                 R"({"unit_price": {"amount": "99999999999999999999"}, "billing_cycle": {"frequency": -3}, "trial_period": {"frequency": 0}})"})
        {
            auto odd = prices::listed(json::parse(text));

            ANSEKAI_CHECK(odd.cents == 0 && odd.frequency == 0 && !odd.trial && !odd.active && odd.name.empty());
        }

        ANSEKAI_CHECK(prices::valid_code("pri_01hx5s1xe8cc8kh6yvk6pfg4k9") && prices::valid_code("pri_a"));

        for (const char *code : {"", "pri_", "pro_01hx", "pri_a/../../customers", "pri_a?x=1", "pri_a b", "pri_ä", "pri_0123456789012345678901234567890123456789012345678901234567890123"})
        {
            ANSEKAI_CHECK(!prices::valid_code(code));
        }
    }

    void replaces_and_remembers()
    {
        Book book;

        prices::replace(book, "studio", "month", price("studio", "month", "pri_a", "pri_b"), 100);
        ANSEKAI_CHECK(book.imported && book.sell.size() == 1 && book.old.empty() && prices::price_for(book, "studio", "month")->id == "pri_a" && prices::price_for(book, "studio", "year") == nullptr);

        // Another one, none, and the first one again: one entry for each, the newest in front, and what is sold isn't old
        prices::replace(book, "studio", "month", price("studio", "month", "pri_c"), 200);
        ANSEKAI_CHECK(book.sell.size() == 1 && book.sell[0].id == "pri_c" && book.old.size() == 1 && book.old[0].id == "pri_a" && book.old[0].replaced_at == 200);
        prices::replace(book, "studio", "month", std::nullopt, 300);
        ANSEKAI_CHECK(book.sell.empty() && book.old.size() == 2 && book.old[0].id == "pri_c" && book.old[0].replaced_at == 300 && book.old[1].id == "pri_a");
        prices::replace(book, "studio", "month", price("studio", "month", "pri_a", "pri_b", 5), 400);
        ANSEKAI_CHECK(book.sell.size() == 1 && book.sell[0].replaced_at == 0 && book.old.size() == 1 && book.old[0].id == "pri_c");
        prices::replace(book, "live", "month", std::nullopt, 500);
        ANSEKAI_CHECK(book.sell.size() == 1 && book.old.size() == 1);

        // The same code with another twin: the entry with the first twin stays, somebody may pay it
        prices::replace(book, "studio", "month", price("studio", "month", "pri_a", "pri_d"), 600);
        ANSEKAI_CHECK(book.old.size() == 2 && book.old[0].again == "pri_b" && prices::price_with(book, "pri_b")->id == "pri_a" && prices::price_with(book, "pri_d")->replaced_at == 0);
        ANSEKAI_CHECK(prices::price_with(book, "pri_nobody") == nullptr && prices::price_with(book, "") == nullptr);

        // A code is of one plan and one interval, as itself and as a twin, sold or old
        for (const char *code : {"pri_a", "pri_b", "pri_c", "pri_d"})
        {
            ANSEKAI_CHECK(prices::owner_of(book, code, "studio", "month") == nullptr);
            ANSEKAI_CHECK(prices::owner_of(book, code, "studio", "year") != nullptr && prices::owner_of(book, code, "live", "month")->plan == "studio");
        }

        ANSEKAI_CHECK(prices::owner_of(book, "", "live", "month") == nullptr && prices::owner_of(book, "pri_e", "live", "month") == nullptr);
        ANSEKAI_CHECK(prices::last_known(book, "studio", "month") == nullptr);
        book.old[1].cents = 100;
        ANSEKAI_CHECK(prices::last_known(book, "studio", "month")->id == "pri_c");
        book.sell[0].cents = 200;
        ANSEKAI_CHECK(prices::last_known(book, "studio", "month")->id == "pri_a" && prices::last_known(book, "studio", "year") == nullptr);
    }

    void starts_a_subscription()
    {
        Book book;

        book.sell = {price("studio", "month", "pri_a"), price("indie", "month", "pri_b"), price("gone", "month", "pri_c"), price("nobody", "month", "pri_d")};
        book.old = {price("studio", "month", "pri_e", "", kNow - kDay + 1), price("studio", "month", "pri_f", "", kNow - kDay), price("studio", "month", "pri_g"), price("indie", "month", "pri_h", "", kNow)};

        auto starts = [&book](const char *code) { return prices::still_sold(book, *prices::price_with(book, code), kNow); };

        // What is sold, and an old one for a day. One from before that was kept has no time and is long gone
        set_plans(kDay - 1);
        ANSEKAI_CHECK(starts("pri_a") && starts("pri_e") && !starts("pri_f") && !starts("pri_g"));

        // A plan that was stopped a moment ago, one that is deleted, and one nobody knows
        ANSEKAI_CHECK(starts("pri_b") && starts("pri_h") && !starts("pri_c") && !starts("pri_d"));

        // A day after its stop nothing of it starts, also a price that was taken away only now
        set_plans(kDay);
        ANSEKAI_CHECK(!starts("pri_b") && !starts("pri_h") && starts("pri_a"));
    }

    void reads_the_env_file()
    {
        set_plans(kDay);

        std::vector<std::string> left_out;
        Book book;

        book.sell = {price("live", "month", "pri_before")};
        book.old = {price("live", "month", "pri_live")};

        auto read = prices::read_list(" studio:month:pri_a:pri_b , indie:year:pri_c,", book, left_out);

        ANSEKAI_CHECK(left_out.empty() && read.size() == 2 && read[0].plan == "studio" && read[0].id == "pri_a" && read[0].again == "pri_b" && read[1].plan == "indie" && read[1].interval == "year" && read[1].again.empty());

        for (const char *entry : {"studio", "studio:month", "studio:month:", "studio:day:pri_a", "solo:month:pri_a", "gone:month:pri_a", "nobody:month:pri_a", ":month:pri_a", "studio:month:a", "studio:month:pri_a:b",
                                  "studio:month:pri_a:pri_a", "studio:month:pri_a:pri_b:pri_c", "studio:month:pri_live", "live:year:pri_live", "studio:month:pri_a:pri_live"})
        {
            left_out.clear();
            ANSEKAI_CHECK(prices::read_list(entry, book, left_out).empty() && left_out.size() == 1 && left_out[0].starts_with(entry));
        }

        // Of two for one place the first counts, and a code twice is of the first plan
        left_out.clear();
        read = prices::read_list("studio:month:pri_a,studio:month:pri_c,live:month:pri_a,live:month:pri_live", book, left_out);
        ANSEKAI_CHECK(read.size() == 2 && read[0].id == "pri_a" && read[1].id == "pri_live" && left_out.size() == 2);
        ANSEKAI_CHECK(prices::read_list("", book, left_out).empty());
    }
} // namespace

int main()
{
    reads_what_is_kept();
    reads_prices_of_paddle();
    replaces_and_remembers();
    starts_a_subscription();
    reads_the_env_file();

    std::puts("ok");
}
