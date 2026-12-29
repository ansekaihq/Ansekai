#include "ansekai/auth/plan_store.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace store = ansekai::auth::plan_store;
using ansekai::auth::Plan;
using ansekai::db::Database;
using ansekai::db::Transaction;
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
    Plan plan_like_studio(const std::string &id, const std::string &name, int64_t cents)
    {
        Plan plan = *ansekai::auth::plan_row("studio");

        plan.id = id;
        plan.name = name;
        plan.cents = cents;
        plan.featured = false;

        return plan;
    }

    // The word of a change that was refused, "done" for one that wasn't
    std::string word(const store::Outcome &outcome)
    {
        return outcome ? outcome->error : "done";
    }

    std::string made_account(Database &database, const std::string &name)
    {
        return *database.query("INSERT INTO users (email, display_name) VALUES ($1, 'Store') RETURNING id", {"store." + name + "@example.com"}).front()[0];
    }

    void a_new_plan(Database &database)
    {
        // Every word the page can show, none of them leaves anything behind
        for (const char *id : {"", "x", "Store", "1store", "-store", "store_one", "store one", "unlimited", "store-with-a-name-too-long"})
        {
            ANSEKAI_CHECK(word(store::create(database, plan_like_studio(id, "Store One", 900))) == "invalid_id");
        }

        ANSEKAI_CHECK(word(store::create(database, plan_like_studio("studio", "Store One", 900))) == "id_taken");

        for (const char *name : {"", " ", "A", " A ", "A name of more than 24 letters", "Broken\xff"})
        {
            ANSEKAI_CHECK(word(store::create(database, plan_like_studio("store-one", name, 900))) == "invalid_name");
        }

        ANSEKAI_CHECK(word(store::create(database, plan_like_studio("store-one", "sTUDIO", 900))) == "name_taken");

        for (int64_t cents : {int64_t{0}, int64_t{99}, int64_t{1000001}, int64_t{-900}})
        {
            ANSEKAI_CHECK(word(store::create(database, plan_like_studio("store-one", "Store One", cents))) == "invalid_cents");
        }

        Plan plan = plan_like_studio("store-one", "  Store\tOne ", 900);

        plan.note_tr = std::string(81, 'a');
        ANSEKAI_CHECK(word(store::create(database, plan)) == "invalid_note");
        plan.note_tr = "Küçük oyunlar için";
        plan.max_loops = 51;

        auto refused = store::create(database, plan);

        ANSEKAI_CHECK(word(refused) == "invalid_limits" && refused->status == 400 && refused->more["field"] == "loops");
        ANSEKAI_CHECK(!ansekai::auth::plan_row("store-one") && database.query("SELECT 1 FROM plans WHERE id LIKE 'store%'").empty());

        // One without spaces around its name, put forward in place of Studio
        plan.max_loops = 3;
        plan.game_limit = std::nullopt;
        plan.featured = true;
        ANSEKAI_CHECK(word(store::create(database, plan)) == "done");

        auto made = ansekai::auth::plan_row("store-one");

        ANSEKAI_CHECK(made && made->name == "Store One" && made->note_tr == "Küçük oyunlar için" && made->max_loops == 3 && !made->game_limit && made->mail_accounts == 5 && made->featured && !made->stopped);
        ANSEKAI_CHECK(!ansekai::auth::plan_row("studio")->featured && ansekai::auth::sellable_plan("store-one"));
        ANSEKAI_CHECK(word(store::create(database, plan)) == "id_taken");

        // Made without being sold
        Plan quiet = plan_like_studio("store-quiet", "Quiet", 900);

        quiet.stopped = 1700000000;
        ANSEKAI_CHECK(word(store::create(database, quiet)) == "done" && ansekai::auth::plan_row("store-quiet")->stopped == 1700000000 && !ansekai::auth::sellable_plan("store-quiet"));

        for (int number = 6; number <= 8; number++)
        {
            ANSEKAI_CHECK(word(store::create(database, plan_like_studio("store-" + std::to_string(number), "Number " + std::to_string(number), 900))) == "done");
        }

        ANSEKAI_CHECK(word(store::create(database, plan_like_studio("store-9", "Number 9", 900))) == "too_many_plans");
    }

    void words_change(Database &database)
    {
        ANSEKAI_CHECK(word(store::change(database, "store-none", "None", "", "", false)) == "plan_not_found" && word(store::change(database, "store-one", "x", "", "", false)) == "invalid_name");
        ANSEKAI_CHECK(word(store::change(database, "store-one", "quiet", "", "", false)) == "name_taken" && word(store::change(database, "store-one", "STORE ONE", "Small", "", true)) == "done");
        ANSEKAI_CHECK(ansekai::auth::plan_label("store-one") == "STORE ONE" && ansekai::auth::plan_row("store-one")->note_en == "Small" && ansekai::auth::plan_row("store-one")->note_tr.empty());

        // The name of the free plan is fixed, its note isn't
        ANSEKAI_CHECK(word(store::change(database, "solo", "Free", "", "", false)) == "invalid_name" && word(store::change(database, "solo", "Solo", "Start here", "Buradan başla", false)) == "done");
        ANSEKAI_CHECK(word(store::change(database, "solo", "Solo", "For your first game", "İlk oyunun için", false)) == "done");
        ANSEKAI_CHECK(word(store::change(database, "studio", "Studio", "", "", true)) == "done" && !ansekai::auth::plan_row("store-one")->featured && ansekai::auth::plan_row("studio")->featured);
    }

    void limits_change(Database &database)
    {
        Plan plan = *ansekai::auth::plan_row("store-one");

        plan.max_loops = 4;
        plan.cents = 1200;
        plan.name = "Not this";
        ANSEKAI_CHECK(!store::ever_used(database, "store-one") && word(store::change_limits(database, plan)) == "done");
        ANSEKAI_CHECK(ansekai::auth::plan_row("store-one")->max_loops == 4 && ansekai::auth::plan_row("store-one")->cents == 1200 && ansekai::auth::plan_label("store-one") == "STORE ONE" &&
                      ansekai::auth::plan_row("store-one")->note_en == "Small");

        plan.max_tick_rate = 61;
        ANSEKAI_CHECK(word(store::change_limits(database, plan)) == "invalid_limits" && ansekai::auth::plan_row("store-one")->max_tick_rate == 20);
        plan.max_tick_rate = 30;
        plan.cents = 1;
        ANSEKAI_CHECK(word(store::change_limits(database, plan)) == "invalid_cents");

        for (const char *id : {"solo", "studio", "live"})
        {
            ANSEKAI_CHECK(word(store::change_limits(database, *ansekai::auth::plan_row(id))) == "plan_used");
        }

        plan.id = "store-none";
        ANSEKAI_CHECK(word(store::change_limits(database, plan)) == "plan_not_found");

        // Once somebody had it, however short, its numbers stay
        std::string account = made_account(database, "limits");

        database.query("UPDATE users SET plan = 'store-6' WHERE id = $1", {account});
        database.query("UPDATE users SET plan = 'solo' WHERE id = $1", {account});
        ANSEKAI_CHECK(store::ever_used(database, "store-6") && word(store::change_limits(database, *ansekai::auth::plan_row("store-6"))) == "plan_used");
    }

    // Everything that keeps a plan from being deleted, one after the other
    void deletes(Database &database)
    {
        auto refused = store::remove(database, "store-one", "production");

        ANSEKAI_CHECK(word(refused) == "plan_sold_lately" && refused->status == 409 && refused->more["until"].is_null());
        ANSEKAI_CHECK(word(store::remove(database, "solo", "production")) == "invalid_id" && word(store::stop(database, "solo")) == "invalid_id" && word(store::remove(database, "store-none", "production")) == "plan_not_found");
        ANSEKAI_CHECK(word(store::stop(database, "store-one")) == "done" && !ansekai::auth::sellable_plan("store-one") && ansekai::auth::choosable_plan("store-one"));

        auto stopped = ansekai::auth::plan_row("store-one")->stopped;

        ANSEKAI_CHECK(stopped && word(store::stop(database, "store-one")) == "done" && ansekai::auth::plan_row("store-one")->stopped == stopped);
        ANSEKAI_CHECK(word(store::sell(database, "store-one")) == "done" && ansekai::auth::sellable_plan("store-one") && word(store::stop(database, "store-one")) == "done");

        std::string account = made_account(database, "uses");
        auto in_use = [&](const char *environment, const char *what, int64_t many, bool named = true)
        {
            auto answer = store::remove(database, "store-one", environment);
            json expected = {{"accounts", 0}, {"names", json::array()}, {"subscriptions", 0}, {"gifts", 0}, {"requests", 0}};

            expected[what] = many;

            if (named)
            {
                expected["names"].push_back("store.uses@example.com");
            }

            return word(answer) == "plan_in_use" && answer->more == expected;
        };

        database.query("UPDATE users SET plan = 'store-one' WHERE id = $1", {account});
        ANSEKAI_CHECK(in_use("production", "accounts", 1));
        database.query("UPDATE users SET plan = 'solo' WHERE id = $1", {account});

        // A test subscription of the sandbox holds a plan only while the sandbox runs, one of production always, also while it is paused
        database.query("INSERT INTO billing_subscriptions (id, user_id, customer_id, status, plan, billing_interval, updated_at, environment) "
                       "VALUES ('sub_store', $1, 'ctm_store', 'active', 'store-one', 'month', now(), 'sandbox')",
                       {account});
        ANSEKAI_CHECK(in_use("sandbox", "subscriptions", 1) && store::use_of(database, "store-one", "production").subscriptions == 0);
        database.query("UPDATE billing_subscriptions SET environment = 'production', status = 'paused' WHERE id = 'sub_store'");
        ANSEKAI_CHECK(in_use("sandbox", "subscriptions", 1) && in_use("production", "subscriptions", 1));
        database.query("UPDATE billing_subscriptions SET plan = 'studio', paid_plan = 'store-one', paid_until = now() + interval '1 day' WHERE id = 'sub_store'");
        ANSEKAI_CHECK(in_use("production", "subscriptions", 1));
        database.query("DELETE FROM billing_subscriptions WHERE id = 'sub_store'");

        // A gift that begins later, one for a jam that nobody has yet, and a request
        database.query("INSERT INTO plan_gifts (user_id, plan, starts_at, ends_at) VALUES ($1, 'store-one', now() + interval '1 month', now() + interval '2 months')", {account});
        ANSEKAI_CHECK(in_use("production", "gifts", 1));
        database.query("UPDATE plan_gifts SET starts_at = now() - interval '2 months', ends_at = now() - interval '1 second' WHERE plan = 'store-one'");

        std::string jam = *database.query("INSERT INTO jams (slug, name, code, seats, ends_at) VALUES ('store-jam', 'Store', 'STOREJAM', 5, now() + interval '1 day') RETURNING id").front()[0];

        database.query("INSERT INTO jam_gifts (jam_id, plan, months, audience, at_end) VALUES ($1, 'store-one', 1, 'all', true)", {jam});
        ANSEKAI_CHECK(in_use("production", "gifts", 1, false));
        database.query("UPDATE jam_gifts SET cancelled_at = now() WHERE jam_id = $1", {jam});
        database.query("INSERT INTO plan_requests (user_id, kind, name, plan, purpose) VALUES ($1, 'individual', 'Store', 'store-one', 'tests')", {account});
        ANSEKAI_CHECK(in_use("production", "requests", 1));
        database.query("UPDATE plan_requests SET status = 'rejected' WHERE plan = 'store-one'");

        // Five names at most, those who have it first
        std::vector<std::string> crowd;

        for (int number = 0; number < 7; number++)
        {
            crowd.push_back(made_account(database, "crowd" + std::to_string(number)));
            database.query("UPDATE users SET plan = 'store-one' WHERE id = $1", {crowd.back()});
        }

        auto use = store::use_of(database, "store-one", "production");

        ANSEKAI_CHECK(use.accounts == 7 && use.names.size() == 5);
        database.query("UPDATE users SET plan = 'solo' WHERE plan = 'store-one'");

        // One with a price of Paddle, in either environment, waits a day after its last sale
        std::string prices = *database.query("SELECT prices::text FROM site_settings").front()[0];

        database.query("UPDATE site_settings SET prices = jsonb_set(prices, '{sandbox}', '{\"imported\": true, \"sell\": [], \"old\": [{\"plan\": \"store-one\", \"interval\": \"month\", \"id\": \"pri_store\"}]}')");
        refused = store::remove(database, "store-one", "production");
        ANSEKAI_CHECK(word(refused) == "plan_sold_lately" && refused->more["until"].is_string() && refused->more["until"].get<std::string>().ends_with("Z"));
        database.query("UPDATE plans SET stopped_at = now() - interval '25 hours' WHERE id = 'store-one'");
        ANSEKAI_CHECK(word(store::remove(database, "store-one", "production")) == "done");
        database.query("UPDATE site_settings SET prices = $1::jsonb", {prices});

        // Gone for everybody who looks for a plan, still there for the bills, and its id is used up
        ANSEKAI_CHECK(!ansekai::auth::choosable_plan("store-one") && ansekai::auth::find_plan("store-one")->max_loops == 4 && ansekai::auth::plan_label("store-one") == "STORE ONE");
        ANSEKAI_CHECK(word(store::remove(database, "store-one", "production")) == "plan_not_found" && word(store::sell(database, "store-one")) == "plan_not_found" &&
                      word(store::change(database, "store-one", "Again", "", "", false)) == "plan_not_found" && word(store::create(database, plan_like_studio("store-one", "Again", 900))) == "id_taken");

        // Its name is free again
        ANSEKAI_CHECK(word(store::create(database, plan_like_studio("store-two", "Store One", 900))) == "done");
    }

    // Whoever gives a plan holds it, and a delete at the same moment sees what they gave
    void a_delete_waits(Database &database)
    {
        std::string account = made_account(database, "race");
        std::atomic<bool> held = false;
        std::string outcome;

        ANSEKAI_CHECK(word(store::stop(database, "store-two")) == "done");

        std::jthread giver([&]
        {
            auto &own = ansekai::db::thread_connection();
            Transaction transaction(own);

            ANSEKAI_CHECK(store::hold(own, "store-two"));
            held = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            own.query("UPDATE users SET plan = 'store-two' WHERE id = $1", {account});
            transaction.commit();
        });

        while (!held)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        ANSEKAI_CHECK(word(store::remove(database, "store-two", "production")) == "plan_in_use");
        giver.join();
        database.query("UPDATE users SET plan = 'solo' WHERE id = $1", {account});

        // The other way round the plan is gone for whoever comes after
        ANSEKAI_CHECK(word(store::remove(database, "store-two", "production")) == "done");

        Transaction transaction(database);

        ANSEKAI_CHECK(!store::hold(database, "store-two") && store::hold(database, "studio"));
    }

    // Many at once never make more plans than there may be
    void many_at_once(Database &database)
    {
        std::atomic<int> made = 0;
        std::atomic<int> refused = 0;

        // Seven live now, one more has room
        ANSEKAI_CHECK(ansekai::auth::living_plans().size() == 7);

        {
            std::vector<std::jthread> threads;

            for (int number = 0; number < 6; number++)
            {
                threads.emplace_back([&made, &refused, number]
                {
                    auto answer = word(store::create(ansekai::db::thread_connection(), plan_like_studio("store-many-" + std::to_string(number), "Many " + std::to_string(number), 900)));

                    made += answer == "done" ? 1 : 0;
                    refused += answer == "too_many_plans" ? 1 : 0;
                });
            }
        }

        ANSEKAI_CHECK(made == 1 && refused == 5 && ansekai::auth::living_plans().size() == store::kMostPlans);
        ANSEKAI_CHECK(database.query("SELECT 1 FROM plans WHERE deleted_at IS NULL").size() == store::kMostPlans);
    }

    // What a caller may still undo doesn't show
    void inside_another_transaction(Database &database)
    {
        {
            Transaction transaction(database);

            ANSEKAI_CHECK(word(store::stop(database, "store-7")) == "done" && ansekai::auth::sellable_plan("store-7"));
        }

        ansekai::auth::load_plans(database);
        ANSEKAI_CHECK(ansekai::auth::sellable_plan("store-7"));

        {
            Transaction transaction(database);

            ANSEKAI_CHECK(word(store::stop(database, "store-7")) == "done");
            transaction.commit();
        }

        ansekai::auth::load_plans(database);
        ANSEKAI_CHECK(!ansekai::auth::sellable_plan("store-7"));
    }

    // What a node hears from its main
    void a_plan_from_elsewhere(Database &database)
    {
        ANSEKAI_CHECK(!store::definition("solo") && !store::definition("live") && !store::definition("unlimited") && !store::definition("store-none"));

        json told = *store::definition("store-8");

        ANSEKAI_CHECK(told["limits"]["loops"] == 5 && told["budgets"]["loopMs"] == 200 && told["cents"] == 900 && store::learn(database, told));

        // The same again writes nothing, one with other limits is written
        told["id"] = "store-far";
        told["name"] = "Number 8"; // A name another plan has, this server may not have heard that that one is gone
        ANSEKAI_CHECK(store::learn(database, told) && ansekai::auth::plan_row("store-far")->max_loops == 5);

        std::string written = *database.query("SELECT xmin::text FROM plans WHERE id = 'store-far'").front()[0];

        ANSEKAI_CHECK(store::learn(database, told) && *database.query("SELECT xmin::text FROM plans WHERE id = 'store-far'").front()[0] == written);
        told["limits"]["loops"] = 7;
        ANSEKAI_CHECK(store::learn(database, told) && ansekai::auth::plan_row("store-far")->max_loops == 7);

        // Nothing out of its range gets in, and the plans of the build stay what they are
        json before = *store::definition("store-far");

        for (const auto &[field, value] : std::vector<std::pair<std::string, json>>{{"/limits/loops", 51}, {"/limits/storageBytes", -1}, {"/limits/games", "many"}, {"/budgets/roomMs", 5000}, {"/budgets", nullptr},
                                                                                   {"/cents", 0}, {"/cents", "900"}, {"/name", ""}, {"/id", "store'; DROP TABLE plans"}, {"/id", "unlimited"}, {"/limits", json::array()}})
        {
            json wrong = told;

            wrong[json::json_pointer(field)] = value;
            ANSEKAI_CHECK(!store::learn(database, wrong));
        }

        ANSEKAI_CHECK(!store::learn(database, nullptr) && !store::learn(database, json::array()) && *store::definition("store-far") == before);
        told["id"] = "live";
        ANSEKAI_CHECK(store::learn(database, told) && ansekai::auth::plan_row("live")->max_loops == 20);
    }

    void clean_up(Database &database)
    {
        database.query("DELETE FROM users WHERE email LIKE 'store.%@example.com'");
        database.query("DELETE FROM jams WHERE slug = 'store-jam'");
        database.query("DELETE FROM plans WHERE id LIKE 'store%'");
        ansekai::auth::load_plans(database);
    }
} // namespace

// It works on a database that has every migration, the tests of the whole server give it theirs. Without one there is nothing to test
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::puts("plan store tests need the address of a database");
        return 0;
    }

    ansekai::db::configure(argv[1], std::chrono::seconds(10));

    Database &database = ansekai::db::thread_connection();

    ansekai::auth::load_plans(database);
    a_new_plan(database);
    words_change(database);
    limits_change(database);
    deletes(database);
    a_delete_waits(database);
    many_at_once(database);
    inside_another_transaction(database);
    a_plan_from_elsewhere(database);
    clean_up(database);
    std::puts("plan store tests passed");
    return 0;
}
