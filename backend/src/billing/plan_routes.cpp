#include "ansekai/billing/plan_routes.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plan_store.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/billing/prices.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/site/critical.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <expected>
#include <format>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::auth::Plan;
using ansekai::auth::plan_store::Outcome;
using ansekai::auth::plan_store::Refusal;
using ansekai::billing::prices::Book;
using ansekai::billing::prices::Listed;
using ansekai::billing::prices::Price;
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::site::critical::in_quotes;
using json = nlohmann::json;
namespace paddle = ansekai::billing::paddle;
namespace plan_store = ansekai::auth::plan_store;
namespace prices = ansekai::billing::prices;

/**
 * Constants
 */
constexpr std::array<const char *, 2> kEnvironments = {"sandbox", "production"};
constexpr std::array<const char *, 2> kIntervals = {"month", "year"};
constexpr std::size_t kRevisionLetters = 16;

namespace
{
    std::string text(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<int64_t> number(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
    }

    std::optional<bool> flag(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() && field->is_boolean() ? std::optional(field->get<bool>()) : std::nullopt;
    }

    json part(const json &object, const char *name)
    {
        return object.is_object() ? object.value(name, json(nullptr)) : json(nullptr);
    }

    bool known_environment(const std::string &environment)
    {
        return std::ranges::contains(kEnvironments, environment, [](const char *name) { return std::string_view(name); });
    }

    Response refused(int status, const char *error, json more = json::object())
    {
        more["error"] = error;

        return {.status = status, .body = more.dump()};
    }

    Response answer_to(const Refusal &refusal)
    {
        return refused(refusal.status, refusal.error.c_str(), refusal.more);
    }

    /**
     * What the page shows
     */
    // The plans and the prices as an admin sees them, or as the database has them while they are held
    struct Standing
    {
        std::vector<Plan> plans;
        json prices;
    };

    Standing standing()
    {
        return {ansekai::auth::all_plans(), ansekai::core::parse_json(ansekai::site::settings()->prices)};
    }

    // The state an admin decided on in one short text: every plan, and which price belongs where. What Paddle says of a price is no part of it, that is learned
    // behind the back of whoever has the page open
    std::string revision_of(const Standing &now)
    {
        json all = json::array();
        auto plans = now.plans;

        std::ranges::sort(plans, {}, &Plan::id);

        for (const Plan &plan : plans)
        {
            all.push_back({ansekai::auth::plan_json(plan), ansekai::auth::budgets_json(plan), plan.stopped.value_or(0), plan.deleted.value_or(0)});
        }

        for (const char *environment : kEnvironments)
        {
            Book book = prices::book_from(now.prices, environment);

            for (const auto *list : {&book.sell, &book.old})
            {
                json codes = json::array();

                for (const Price &price : *list)
                {
                    codes.push_back({price.plan, price.interval, price.id, price.again});
                }

                all.push_back(std::move(codes));
            }
        }

        return ansekai::auth::sha256_hex(all.dump()).substr(0, kRevisionLetters);
    }

    json price_json(const Price *price)
    {
        if (price == nullptr)
        {
            return nullptr;
        }

        // Without an amount until Paddle was asked about it, which only a price from the env file waits for
        return {{"id", price->id},
                {"again", price->again},
                {"cents", price->cents ? json(*price->cents) : json(nullptr)},
                {"currency", price->cents ? json(price->currency) : json(nullptr)},
                {"trial", prices::trial_json(price->trial)}};
    }

    // Everything the page Plans shows, each change answers with it
    Response page()
    {
        auto &database = ansekai::db::thread_connection();
        std::string environment = paddle::environment();
        Standing now = standing();
        std::map<std::string, int64_t> accounts;
        std::map<std::string, int64_t> subscriptions;
        json plans = json::array();

        for (const auto &row : database.query("SELECT plan, count(*) FROM users GROUP BY plan"))
        {
            accounts[*row[0]] = std::stoll(*row[1]);
        }

        // Those that keep a plan from being deleted, see plan_store::use_of
        for (const auto &row : database.query("SELECT plan, count(*) FROM billing_subscriptions WHERE status <> 'canceled' AND (environment = 'production' OR environment = $1) GROUP BY plan", {environment}))
        {
            subscriptions[*row[0]] = std::stoll(*row[1]);
        }

        for (const Plan &plan : now.plans)
        {
            if (plan.deleted)
            {
                continue;
            }

            json item = ansekai::auth::plan_json(plan);

            item["stoppedAt"] = plan.stopped ? json(std::format("{:%Y-%m-%dT%H:%M:%SZ}", std::chrono::sys_seconds(std::chrono::seconds(*plan.stopped)))) : json(nullptr);
            item["used"] = plan_store::ever_used(database, plan.id);
            item["accounts"] = accounts[plan.id];
            item["subscriptions"] = subscriptions[plan.id];
            item["budgets"] = ansekai::auth::budgets_json(plan);
            item["trial"] = prices::trial_on(plan.id);

            for (const char *name : kEnvironments)
            {
                Book book = prices::book_from(now.prices, name);

                for (const char *interval : kIntervals)
                {
                    item["prices"][name][interval] = price_json(prices::price_for(book, plan.id, interval));
                }
            }

            plans.push_back(std::move(item));
        }

        return {.body = json{{"plans", plans},
                             {"keys", {{"sandbox", paddle::has_keys("sandbox")}, {"production", paddle::has_keys("production")}}},
                             {"environment", environment},
                             {"most", plan_store::kMostPlans},
                             {"revision", revision_of(now)}}
                            .dump()};
    }

    Response show_plans(const Request &request)
    {
        return ansekai::site::admin_of(request) ? page() : error_response(404, "not_found");
    }

    /**
     * Words for people
     */
    // $19.50 and 19,50 $, like the page Plans writes them
    std::string dollars(int64_t cents, bool tr = false)
    {
        std::string amount = cents % 100 == 0 ? std::to_string(cents / 100) : std::format("{}{}{:02}", cents / 100, tr ? ',' : '.', cents % 100);

        return tr ? amount + " $" : "$" + amount;
    }

    std::string bytes_text(int64_t bytes)
    {
        for (auto [unit, name] : {std::pair<int64_t, const char *>{1'000'000'000'000, "TB"}, {1'000'000'000, "GB"}, {1'000'000, "MB"}, {1000, "KB"}})
        {
            if (bytes >= unit)
            {
                return bytes % unit == 0 ? std::format("{} {}", bytes / unit, name) : std::format("{:.2f} {}", static_cast<double>(bytes) / static_cast<double>(unit), name);
            }
        }

        return std::format("{} B", bytes);
    }

    // 10,000,000 and 10.000.000
    std::string count_text(int64_t count, bool tr)
    {
        std::string digits = std::to_string(count);

        for (std::size_t place = digits.size(); place > 3; place -= 3)
        {
            digits.insert(place - 3, 1, tr ? '.' : ',');
        }

        return digits;
    }

    std::string trial_text(const prices::Trial &trial, bool tr)
    {
        constexpr std::array<std::pair<std::string_view, const char *>, 4> kTurkish = {{{"day", "gün"}, {"week", "hafta"}, {"month", "ay"}, {"year", "yıl"}}};
        auto unit = std::ranges::find(kTurkish, trial.interval, &std::pair<std::string_view, const char *>::first);

        if (tr)
        {
            return std::format("{} {} ücretsiz", trial.frequency, unit == kTurkish.end() ? "?" : unit->second);
        }

        return std::format("{} {}{} free", trial.frequency, unit == kTurkish.end() ? "?" : unit->first, trial.frequency == 1 ? "" : "s");
    }

    // Every limit of a plan with its name, in the order the page has them
    std::vector<std::pair<std::string, std::string>> limits_text(const Plan &plan, bool tr)
    {
        auto many = [tr](int64_t count) { return count_text(count, tr); };
        auto or_none = [&](const std::optional<int> &limit) { return limit ? many(*limit) : std::string(tr ? "sınırsız" : "no limit"); };

        return {{tr ? "Oyun" : "Games", or_none(plan.game_limit)},
                {tr ? "Bulut kaydı" : "Cloud saves", bytes_text(plan.storage_bytes)},
                {tr ? "En büyük dosya" : "Largest file", bytes_text(plan.max_file_size)},
                {tr ? "Bellekteki önbellek" : "Cache in memory", bytes_text(plan.cache_memory)},
                {tr ? "Diskteki önbellek" : "Cache on disk", bytes_text(plan.cache_disk)},
                {tr ? "Döngü" : "Loops", many(plan.max_loops)},
                {tr ? "Döngü tick hızı" : "Ticks of loops", many(plan.max_tick_rate)},
                {tr ? "Döngülerin kod süresi" : "Code time of loops", std::format("{} ms", plan.loop_budget_ms)},
                {tr ? "Oda" : "Rooms", many(plan.max_rooms)},
                {tr ? "Oda tick hızı" : "Ticks of rooms", many(plan.max_room_tick_rate)},
                {tr ? "Odaların kod süresi" : "Code time of rooms", std::format("{} ms", plan.room_budget_ms)},
                {tr ? "Oda bölgesi" : "Regions of rooms", many(plan.max_room_regions)},
                {tr ? "Aylık plugin çalıştırma" : "Plugin runs a month", many(plan.included_runs)},
                {tr ? "Dahil kullanım" : "Use included", dollars(plan.included_cents, tr)},
                {tr ? "Mail hesabı" : "Mail accounts", or_none(plan.mail_accounts)},
                {tr ? "Günlük mail" : "Mails a day", many(plan.mail_day)}};
    }

    std::string where_text(const std::string &environment, bool tr)
    {
        return environment == "production" ? (tr ? "gerçek parayla" : "for real money") : (tr ? "Paddle test ortamında" : "in the sandbox of Paddle");
    }

    std::string interval_text(std::string_view interval, bool tr)
    {
        return interval == "year" ? (tr ? "Yıllık" : "A year") : (tr ? "Aylık" : "A month");
    }

    // A price as it is kept and as Paddle tells it: its code, its name there, what it takes and its trial
    std::string price_text(const std::optional<Price> &price, const std::string &name, bool tr)
    {
        if (!price)
        {
            return tr ? "fiyat yok, kimse satın alamaz" : "no price, nobody can buy it";
        }

        std::string said = price->id;

        if (!name.empty())
        {
            said += " " + in_quotes(name);
        }

        if (price->cents)
        {
            said += ", " + (price->currency == "USD" ? dollars(*price->cents, tr) : std::format("{}.{:02} {}", *price->cents / 100, *price->cents % 100, in_quotes(price->currency)));
        }

        if (price->trial)
        {
            said += ", " + trial_text(*price->trial, tr);
        }

        if (!price->again.empty())
        {
            said += tr ? ", denemesiz olan " + price->again : ", without the trial " + price->again;
        }

        return said;
    }

    /**
     * Prices an admin types
     */
    // A price of a plan before and after a change
    struct Slot
    {
        std::string environment;
        std::string interval;
        std::optional<Price> before;
        std::optional<Price> after;
        std::string name; // Of the new one in Paddle
        bool changed = false;
    };

    // Ask Paddle about a code. Empty when it has none like this, a response when it can't be asked. One request holds one place, however many codes it asks about
    std::expected<std::optional<Listed>, Response> look_up(const std::string &environment, const std::string &code, std::optional<paddle::Place> &place)
    {
        if (!paddle::has_keys(environment))
        {
            return std::unexpected(error_response(409, "payments_not_configured"));
        }

        if (!place)
        {
            place.emplace();
        }

        if (!place->taken)
        {
            return std::unexpected(paddle::busy());
        }

        auto told = paddle::call_in(environment, "GET", "/prices/" + code + "?include=product");

        // A key that may read prices and no products: the price is asked alone, only the name of its product is missing then
        if (told.status == 403)
        {
            told = paddle::call_in(environment, "GET", "/prices/" + code);
        }

        if (told.status == 404)
        {
            return std::nullopt;
        }

        if (told.status != 200 || !told.body.is_object())
        {
            return std::unexpected(paddle::failed(told));
        }

        return prices::listed(told.body);
    }

    bool renews_every(const std::optional<Listed> &price, const std::string &interval)
    {
        return price && price->active && price->interval == interval && price->frequency == 1;
    }

    // What an admin typed for a plan and an interval: {id, again} or null for no price. Only a code that wasn't there before is asked of Paddle
    std::expected<Slot, Response> read_slot(const std::string &environment, const Book &book, const Plan &plan, const std::string &interval, const json &typed, std::optional<paddle::Place> &place)
    {
        const Price *before = prices::price_for(book, plan.id, interval);
        Slot slot{.environment = environment, .interval = interval, .before = before != nullptr ? std::optional(*before) : std::nullopt, .after = {}, .name = {}};

        if (typed.is_null())
        {
            slot.changed = slot.before.has_value();

            return slot;
        }

        if (!typed.is_object())
        {
            return std::unexpected(error_response(400, "invalid_request"));
        }

        Price price{.plan = plan.id, .interval = interval, .id = text(typed, "id"), .again = text(typed, "again")};

        if (slot.before && slot.before->id == price.id && slot.before->again == price.again)
        {
            slot.after = slot.before;

            return slot;
        }

        if (!prices::valid_code(price.id))
        {
            return std::unexpected(refused(400, "price_not_sold", {{"price", price.id}}));
        }

        if (!price.again.empty() && (!prices::valid_code(price.again) || price.again == price.id))
        {
            return std::unexpected(refused(400, "price_not_same", {{"price", price.again}}));
        }

        // Somebody may still pay it for the other plan, and Paddle only tells the price: they would all move
        for (const std::string &code : {price.id, price.again})
        {
            if (const Price *owner = code.empty() ? nullptr : prices::owner_of(book, code, plan.id, interval))
            {
                return std::unexpected(refused(409, "price_taken", {{"price", code}, {"plan", owner->plan}, {"interval", owner->interval}}));
            }
        }

        if (slot.before && slot.before->id == price.id && slot.before->cents)
        {
            price.cents = slot.before->cents;
            price.currency = slot.before->currency;
            price.trial = slot.before->trial;
        }
        else
        {
            auto main = look_up(environment, price.id, place);

            if (!main)
            {
                return std::unexpected(main.error());
            }

            if (!renews_every(*main, interval))
            {
                return std::unexpected(refused(400, "price_not_sold", {{"price", price.id}}));
            }

            price.cents = (*main)->cents;
            price.currency = (*main)->currency;
            price.trial = (*main)->trial;
            slot.name = (*main)->name;
        }

        // Charges, the balance and the revenue count in dollars
        if (price.currency != "USD")
        {
            return std::unexpected(refused(400, "price_currency", {{"price", price.id}, {"currency", price.currency}}));
        }

        if (!price.again.empty())
        {
            auto again = look_up(environment, price.again, place);

            if (!again)
            {
                return std::unexpected(again.error());
            }

            if (!renews_every(*again, interval) || (*again)->trial || (*again)->cents != *price.cents || (*again)->currency != price.currency)
            {
                return std::unexpected(refused(400, "price_not_same", {{"price", price.again}}));
            }
        }

        slot.after = std::move(price);
        slot.changed = true;

        return slot;
    }

    // The codes an admin typed for a plan, {environment: {month, year}}. An environment that isn't there stays as it is
    std::expected<std::vector<Slot>, Response> read_codes(const json &stored, const Plan &plan, const json &codes)
    {
        std::optional<paddle::Place> place;
        std::vector<Slot> slots;

        if (!codes.is_null() && !codes.is_object())
        {
            return std::unexpected(error_response(400, "invalid_request"));
        }

        for (const auto &[environment, typed] : codes.items())
        {
            if (!known_environment(environment))
            {
                return std::unexpected(error_response(400, "invalid_environment"));
            }

            if (!typed.is_null() && !typed.is_object())
            {
                return std::unexpected(error_response(400, "invalid_request"));
            }
        }

        for (const char *environment : kEnvironments)
        {
            const json typed = part(codes, environment);

            if (typed.is_null())
            {
                continue;
            }

            Book book = prices::book_from(stored, environment);

            for (const char *interval : kIntervals)
            {
                // One that was forgotten isn't one that goes
                if (!typed.contains(interval) && prices::price_for(book, plan.id, interval) != nullptr)
                {
                    return std::unexpected(error_response(400, "invalid_request"));
                }

                auto slot = read_slot(environment, book, plan, interval, part(typed, interval), place);

                if (!slot)
                {
                    return std::unexpected(slot.error());
                }

                slots.push_back(std::move(*slot));
            }
        }

        return slots;
    }

    // The site, the gifts and the order of the plans go by the price of the plan, the card by the one of Paddle: for real money a month costs the same in both.
    // Looked at once everything of a change is known, so the price of a plan and its code can move together. In the sandbox they may differ, no money moves
    std::optional<Response> month_differs(const json &stored, const Plan &plan, const std::vector<Slot> &slots)
    {
        Book book = prices::book_from(stored, "production");
        const Price *month = prices::price_for(book, plan.id, "month");
        auto typed = std::ranges::find_if(slots, [](const Slot &slot) { return slot.environment == "production" && slot.interval == "month"; });

        if (typed != slots.end())
        {
            month = typed->after ? &*typed->after : nullptr;
        }

        if (month == nullptr || !month->cents || *month->cents == plan.cents)
        {
            return std::nullopt;
        }

        return refused(409, "price_differs", {{"price", month->id}, {"listed", plan.cents}, {"paddle", *month->cents}});
    }

    std::vector<Slot> changed_ones(std::vector<Slot> slots)
    {
        std::erase_if(slots, [](const Slot &slot) { return !slot.changed; });

        return slots;
    }

    std::vector<std::string> environments_of(const std::vector<Slot> &slots)
    {
        std::vector<std::string> environments;

        for (const Slot &slot : slots)
        {
            if (!std::ranges::contains(environments, slot.environment))
            {
                environments.push_back(slot.environment);
            }
        }

        return environments;
    }

    // Only slots that change something
    void put_slots(json &stored, const std::string &plan, const std::vector<Slot> &slots)
    {
        int64_t now = prices::now_seconds();

        for (const Slot &slot : slots)
        {
            Book book = prices::book_from(stored, slot.environment);

            prices::replace(book, plan, slot.interval, slot.after, now);
            prices::put_book(stored, slot.environment, book);
        }
    }

    // What the new prices of a plan mean, beside themselves
    void add_notes(std::vector<std::string> &words, const Plan &plan, const std::vector<Slot> &slots, bool tr)
    {
        for (const Slot &slot : slots)
        {
            if (slot.after && slot.interval == "month" && *slot.after->cents != plan.cents)
            {
                words.push_back(tr ? std::format("Plan ayda {} diyor, Paddle bu fiyat için {} alıyor", dollars(plan.cents, tr), dollars(*slot.after->cents, tr))
                                   : std::format("The plan says {} a month, Paddle takes {} for this price", dollars(plan.cents), dollars(*slot.after->cents)));
            }
        }

        // Payments run from the first code on, also while the plan with it isn't sold
        std::string environment = paddle::environment();
        bool first = ansekai::site::settings()->payments_enabled && !prices::runs(environment) &&
                     std::ranges::any_of(slots, [&](const Slot &slot) { return slot.environment == environment && slot.after; });

        if (first)
        {
            words.push_back(tr ? "Ödemeler bununla başlar, bundan sonra planların üstündeki kullanım ücretlidir" : "Payments begin with it, use above the plans has a price from then on");
        }
    }

    /**
     * Critical changes
     */
    // A change of the plans or the prices that was read and checked. It is done inside a transaction with all of them held
    struct Change
    {
        std::function<Outcome(Database &database, json &stored)> apply; // `stored` are the prices of both environments, what stands in them afterwards is kept
        std::vector<std::string> words;                                // What it does, the first line names it
        std::vector<std::string> sells_in = {};                        // The environments whose prices change
    };

    struct Asked
    {
        Database &database;
        const json &body;
        Standing now; // The state the admin decided on
        bool tr;

        std::string say(std::string english, std::string turkish) const
        {
            return tr ? std::move(turkish) : std::move(english);
        }

        const Plan *plan(const std::string &id) const
        {
            auto found = std::ranges::find(now.plans, id, &Plan::id);

            return found == now.plans.end() || found->deleted ? nullptr : &*found;
        }
    };

    using Changed = std::expected<Change, Response>;
    using Reader = Changed (*)(const Asked &asked);

    // Somebody changed something since the admin looked. The next look has to show it, also when it was done past this server
    Response plans_changed(Database &database)
    {
        ansekai::auth::load_plans(database);
        ansekai::site::load(database);

        return error_response(409, "plans_changed");
    }

    // Do a change in one transaction: the plans and the prices are held and as the admin saw them, or nothing is done. Without `keep` it is undone again, which
    // tells whether it would work
    std::optional<Response> carry_out(Database &database, const std::string &seen, const Change &change, bool keep)
    {
        {
            Transaction transaction(database);

            ansekai::db::line_up(database, "plans");

            json stored = ansekai::core::stored_json(*database.query("SELECT prices::text FROM site_settings FOR UPDATE").front()[0]);
            const json before = stored;

            if (revision_of({ansekai::auth::read_plans(database, true), stored}) == seen)
            {
                if (auto refusal = change.apply(database, stored))
                {
                    return answer_to(*refusal);
                }

                if (stored != before)
                {
                    database.query("UPDATE site_settings SET prices = $1::jsonb", {stored.dump()});
                }

                if (keep)
                {
                    transaction.commit();
                }

                return std::nullopt;
            }
        }

        return plans_changed(database);
    }

    // Read a change on the state its admin decided on
    Changed read_change(Database &database, const json &body, bool tr, Reader read)
    {
        Asked asked{database, body, standing(), tr};

        if (revision_of(asked.now) != text(body, "revision"))
        {
            return std::unexpected(plans_changed(database));
        }

        return read(asked);
    }

    // The limits, the budgets and the price of a plan as they were typed
    std::optional<Response> read_numbers(const json &limits, const json &budgets, const std::optional<int64_t> &cents, Plan &plan)
    {
        if (std::string wrong = ansekai::auth::check_limits(limits, budgets, plan); !wrong.empty())
        {
            return refused(400, "invalid_limits", {{"field", wrong}});
        }

        if (!cents)
        {
            return refused(400, "invalid_cents");
        }

        plan.cents = *cents;

        return std::nullopt;
    }

    // What a save does: the first line says which part of the plan changes, then every number and every price as it was and as it will be
    std::vector<std::string> save_words(const Asked &asked, const Plan &before, const Plan &after, const std::vector<Slot> &slots)
    {
        const std::string name = in_quotes(after.name);
        const auto environments = environments_of(slots);
        auto old_limits = limits_text(before, asked.tr);
        auto new_limits = limits_text(after, asked.tr);
        std::vector<std::string> numbers;
        std::vector<std::string> words;

        for (std::size_t index = 0; index < new_limits.size(); index++)
        {
            if (const auto &[limit, value] = new_limits[index]; value != old_limits[index].second)
            {
                numbers.push_back(asked.say(std::format("{}: {} until now, {} from now on", limit, old_limits[index].second, value),
                                            std::format("{}: şimdiye kadar {}, bundan sonra {}", limit, old_limits[index].second, value)));
            }
        }

        const bool limits = !numbers.empty();
        const bool price = before.cents != after.cents;

        if (price)
        {
            numbers.insert(numbers.begin(), asked.say(std::format("Price a month: {} until now, {} from now on", dollars(before.cents), dollars(after.cents)),
                                                      std::format("Aylık fiyat: şimdiye kadar {}, bundan sonra {}", dollars(before.cents, true), dollars(after.cents, true))));
        }

        if (!numbers.empty() && !slots.empty())
        {
            words.push_back(asked.say("Change the plan " + name + " and what it is sold for", name + " planını ve satıldığı fiyatları değiştir"));
        }
        else if (environments.size() > 1)
        {
            words.push_back(asked.say("Change the prices of the plan " + name + ", for real money and in the sandbox of Paddle", name + " planının hem gerçek parayla hem Paddle test ortamında satılan fiyatlarını değiştir"));
        }
        else if (!slots.empty())
        {
            words.push_back(environments.front() == "production" ? asked.say("Change the prices of the plan " + name + " for real money", name + " planının gerçek parayla satılan fiyatlarını değiştir")
                                                                 : asked.say("Change the prices of the plan " + name + " in the sandbox of Paddle", name + " planının Paddle test ortamındaki fiyatlarını değiştir"));
        }
        else if (price)
        {
            words.push_back(limits ? asked.say("Change the price and the limits of the plan " + name, name + " planının fiyatını ve limitlerini değiştir")
                                   : asked.say("Change the price of the plan " + name, name + " planının fiyatını değiştir"));
        }
        else
        {
            words.push_back(asked.say("Change the limits of the plan " + name, name + " planının limitlerini değiştir"));
        }

        // The first line says where already when nothing but the prices of one environment change
        const bool placed = numbers.empty() && environments.size() == 1;

        words.insert(words.end(), numbers.begin(), numbers.end());

        for (const Slot &slot : slots)
        {
            std::string which = interval_text(slot.interval, asked.tr) + (placed ? "" : ", " + where_text(slot.environment, asked.tr));

            words.push_back(which + asked.say(", until now: ", ", şimdiye kadar: ") + price_text(slot.before, "", asked.tr));
            words.push_back(which + asked.say(", from now on: ", ", bundan sonra: ") + price_text(slot.after, slot.name, asked.tr));
        }

        if (words.size() == 1)
        {
            words.push_back(asked.say("Everything in it stays as it is", "İçindeki her şey olduğu gibi kalır"));
        }

        if (std::ranges::any_of(slots, [](const Slot &slot) { return slot.before.has_value(); }))
        {
            words.push_back(asked.say("Whoever pays the price until now keeps it", "Şimdiye kadarki fiyatı ödeyenler onu ödemeye devam eder"));
        }

        add_notes(words, after, slots, asked.tr);

        return words;
    }

    Changed create_plan(const Asked &asked)
    {
        const json typed = part(asked.body, "plan");
        const json note = part(typed, "note");
        const json codes = part(asked.body, "prices");
        Plan plan;

        if (!typed.is_object())
        {
            return std::unexpected(error_response(400, "invalid_request"));
        }

        if (!note.is_null() && !note.is_object())
        {
            return std::unexpected(error_response(400, "invalid_note"));
        }

        if (auto wrong = read_numbers(part(typed, "limits"), part(typed, "budgets"), number(typed, "cents"), plan))
        {
            return std::unexpected(*wrong);
        }

        plan.id = text(typed, "id");
        plan.name = text(typed, "name");
        plan.note_en = text(note, "en");
        plan.note_tr = text(note, "tr");
        plan.featured = flag(typed, "featured").value_or(false);

        bool sold = flag(typed, "sold").value_or(true);

        if (!sold)
        {
            plan.stopped = prices::now_seconds();
        }

        Change change{.apply = [plan](Database &database, json &) { return plan_store::create(database, plan); }, .words = {}};
        std::vector<Slot> slots;

        // Whether there can be such a plan is known before Paddle is asked about its prices
        if (!codes.is_null())
        {
            if (auto wrong = carry_out(asked.database, text(asked.body, "revision"), change, false))
            {
                return std::unexpected(*wrong);
            }

            auto read = read_codes(asked.now.prices, plan, codes);

            if (!read)
            {
                return std::unexpected(read.error());
            }

            if (auto wrong = month_differs(asked.now.prices, plan, *read))
            {
                return std::unexpected(*wrong);
            }

            slots = changed_ones(*read);
            change.sells_in = environments_of(slots);
        }

        std::string name = in_quotes(plan.name);
        std::string all;

        for (const auto &[limit, value] : limits_text(plan, asked.tr))
        {
            all += (all.empty() ? "" : ", ") + limit + " " + value;
        }

        change.words = {asked.say(std::format("Make the plan {} for {} a month", name, dollars(plan.cents)), std::format("{} planını ayda {} fiyatla oluştur", name, dollars(plan.cents, true))),
                        asked.say("Its short name is " + in_quotes(plan.id) + ", that stays", "Kısa kodu " + in_quotes(plan.id) + ", bu değişmez"),
                        sold ? asked.say("It is sold right away", "Hemen satışa çıkar") : asked.say("It isn't sold yet", "Henüz satılmaz"), all};

        for (const Slot &slot : slots)
        {
            change.words.push_back(interval_text(slot.interval, asked.tr) + ", " + where_text(slot.environment, asked.tr) + ": " + price_text(slot.after, slot.name, asked.tr));
        }

        add_notes(change.words, plan, slots, asked.tr);
        change.apply = [plan, slots](Database &database, json &stored)
        {
            auto refusal = plan_store::create(database, plan);

            if (!refusal)
            {
                put_slots(stored, plan.id, slots);
            }

            return refusal;
        };

        return change;
    }

    // The numbers of a plan and its prices in one go, each of them only when it is named. The words tell every one of them before and after
    Changed save_plan(const Asked &asked)
    {
        const Plan *before = asked.plan(text(asked.body, "id"));

        if (before == nullptr)
        {
            return std::unexpected(error_response(404, "plan_not_found"));
        }

        const std::string seen = text(asked.body, "revision");
        const json limits = part(asked.body, "limits");
        const json budgets = part(asked.body, "budgets");
        const json cents = part(asked.body, "cents");
        const json codes = part(asked.body, "prices");
        const bool numbers = !limits.is_null() || !budgets.is_null() || !cents.is_null();
        Plan plan = *before;
        Change change{.apply = {}, .words = {}};

        if (!numbers && codes.is_null())
        {
            return std::unexpected(error_response(400, "invalid_request"));
        }

        if (!codes.is_null() && plan.id == ansekai::auth::kSolo)
        {
            return std::unexpected(error_response(400, "invalid_id"));
        }

        if (numbers)
        {
            if (plan_store::ever_used(asked.database, plan.id))
            {
                return std::unexpected(error_response(409, "plan_used"));
            }

            if (auto wrong = read_numbers(limits.is_null() ? ansekai::auth::plan_json(plan)["limits"] : limits, budgets.is_null() ? ansekai::auth::budgets_json(plan) : budgets,
                                          cents.is_null() ? std::optional(plan.cents) : number(asked.body, "cents"), plan))
            {
                return std::unexpected(*wrong);
            }

            change.apply = [plan](Database &database, json &) { return plan_store::change_limits(database, plan); };

            // Whether the plan can be like this is known before Paddle is asked about its prices
            if (auto wrong = carry_out(asked.database, seen, change, false))
            {
                return std::unexpected(*wrong);
            }
        }

        auto read = read_codes(asked.now.prices, plan, codes);

        if (!read)
        {
            return std::unexpected(read.error());
        }

        std::vector<Slot> slots = changed_ones(*read);
        bool month = std::ranges::any_of(slots, [](const Slot &slot) { return slot.environment == "production" && slot.interval == "month"; });

        // A price that was taken over from the env file may cost something else than its plan says, whoever changes neither of them isn't held up by it
        if (month || plan.cents != before->cents)
        {
            if (auto wrong = month_differs(asked.now.prices, plan, *read))
            {
                return std::unexpected(*wrong);
            }
        }

        change.sells_in = environments_of(slots);
        change.words = save_words(asked, *before, plan, slots);
        change.apply = [plan, numbers, slots](Database &database, json &stored)
        {
            auto refusal = numbers ? plan_store::change_limits(database, plan) : Outcome();

            if (!refusal)
            {
                put_slots(stored, plan.id, slots);
            }

            return refusal;
        };

        return change;
    }

    // The prices of a plan as they stand, one line for each
    void add_prices(std::vector<std::string> &words, const Asked &asked, const Plan &plan, std::string_view environment)
    {
        Book book = prices::book_from(asked.now.prices, std::string(environment));

        for (const char *interval : kIntervals)
        {
            if (const Price *price = prices::price_for(book, plan.id, interval))
            {
                words.push_back(interval_text(interval, asked.tr) + ", " + where_text(std::string(environment), asked.tr) + ": " + price_text(*price, "", asked.tr));
            }
        }
    }

    Changed sell_plan(const Asked &asked)
    {
        const Plan *plan = asked.plan(text(asked.body, "id"));

        if (plan == nullptr)
        {
            return std::unexpected(error_response(404, "plan_not_found"));
        }

        std::string name = in_quotes(plan->name);
        std::string environment = paddle::environment();
        Change change{.apply = [id = plan->id](Database &database, json &) { return plan_store::sell(database, id); },
                      .words = {asked.say(std::format("Sell the plan {} for {} a month", name, dollars(plan->cents)), std::format("{} planını ayda {} fiyatla satışa aç", name, dollars(plan->cents, true)))}};

        add_prices(change.words, asked, *plan, environment);

        if (change.words.size() == 1)
        {
            change.words.push_back(asked.say("It has no price " + where_text(environment, false) + ", so nobody can buy it yet",
                                             "Henüz " + where_text(environment, true) + " bir fiyatı yok, kimse satın alamaz"));
        }

        return change;
    }

    Changed delete_plan(const Asked &asked)
    {
        const Plan *plan = asked.plan(text(asked.body, "id"));

        if (plan == nullptr)
        {
            return std::unexpected(error_response(404, "plan_not_found"));
        }

        std::string name = in_quotes(plan->name);
        Change change{.apply = [id = plan->id](Database &database, json &stored)
                      {
                          auto refusal = plan_store::remove(database, id, paddle::environment());

                          if (refusal)
                          {
                              return refusal;
                          }

                          // Its prices are sold no more and stay known: one of them can never belong to another plan
                          for (const char *environment : kEnvironments)
                          {
                              Book book = prices::book_from(stored, environment);

                              for (const char *interval : kIntervals)
                              {
                                  if (prices::price_for(book, id, interval) != nullptr)
                                  {
                                      prices::replace(book, id, interval, std::nullopt, prices::now_seconds());
                                      prices::put_book(stored, environment, book);
                                  }
                              }
                          }

                          return refusal;
                      },
                      .words = {asked.say("Delete the plan " + name + " for good", name + " planını kalıcı olarak sil"),
                                asked.say("It can't be brought back, and no plan can have its short name " + in_quotes(plan->id) + " again",
                                          "Geri getirilemez ve " + in_quotes(plan->id) + " kısa kodunu başka hiçbir plan alamaz")}};

        for (const char *environment : kEnvironments)
        {
            add_prices(change.words, asked, *plan, environment);
        }

        return change;
    }

    // The words of a critical change for its mail, or the answer it would get anyway
    ansekai::site::critical::Words words_of(Database &database, const json &body, bool tr, Reader read)
    {
        auto change = read_change(database, body, tr, read);

        if (!change)
        {
            return std::unexpected(change.error());
        }

        if (auto refusal = carry_out(database, text(body, "revision"), *change, false))
        {
            return std::unexpected(*refusal);
        }

        return change->words;
    }

    // What the admin side asks for, or the answer instead
    std::expected<json, Response> body_of(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return std::unexpected(error_response(404, "not_found"));
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return std::unexpected(error_response(400, "invalid_request"));
        }

        return body;
    }

    // A critical change as a route. The guard of the admin side let it through with its code, or this server asks for none
    Response run_change(const Request &request, Reader read)
    {
        auto body = body_of(request);

        if (!body)
        {
            return body.error();
        }

        auto &database = ansekai::db::thread_connection();
        auto change = read_change(database, *body, false, read);

        if (!change)
        {
            return change.error();
        }

        if (auto refusal = carry_out(database, text(*body, "revision"), *change, true))
        {
            return *refusal;
        }

        ansekai::auth::load_plans(database);
        ansekai::site::load(database);
        ansekai::billing::sale_changed();
        std::cerr << "plans: " << change->words.front() << ", by the admin from " << request.peer << std::endl;

        // With the second step every admin gets the words of the change. Without it a price still doesn't change without a mail
        if (!ansekai::site::second_step_required())
        {
            auto admin = ansekai::site::admin_of(request);
            auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());

            for (const std::string &environment : change->sells_in)
            {
                ansekai::mail::send_to_user(database, admin ? admin->id : "", ansekai::mail::templates::kPaymentsChanged,
                                            {{"prices", environment}, {"time", std::format("{:%Y-%m-%d %H:%M}", now)}, {"address", request.peer}});
            }
        }

        return page();
    }

    /**
     * Changes nobody has to confirm: words, and what only stops something
     */
    Response change_words(const Request &request)
    {
        auto body = body_of(request);

        if (!body)
        {
            return body.error();
        }

        const json note = part(*body, "note");
        auto featured = flag(*body, "featured");

        if (!note.is_object())
        {
            return error_response(400, "invalid_note");
        }

        if (!featured)
        {
            return error_response(400, "invalid_request");
        }

        if (auto refusal = plan_store::change(ansekai::db::thread_connection(), text(*body, "id"), text(*body, "name"), text(note, "en"), text(note, "tr"), *featured))
        {
            return answer_to(*refusal);
        }

        return page();
    }

    Response stop_plan(const Request &request)
    {
        auto body = body_of(request);

        if (!body)
        {
            return body.error();
        }

        if (auto refusal = plan_store::stop(ansekai::db::thread_connection(), text(*body, "id")))
        {
            return answer_to(*refusal);
        }

        ansekai::billing::sale_changed();

        return page();
    }

    // The free trial of a plan. Off, nobody gets it: a subscription that begins in one anyway is charged at once
    Response turn_trial(const Request &request)
    {
        auto body = body_of(request);

        if (!body)
        {
            return body.error();
        }

        std::string id = text(*body, "id");
        auto on = flag(*body, "on");

        if (!on)
        {
            return error_response(400, "invalid_request");
        }

        if (id == ansekai::auth::kSolo)
        {
            return error_response(400, "invalid_id");
        }

        if (!ansekai::auth::choosable_plan(id))
        {
            return error_response(404, "plan_not_found");
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET trials = trials || jsonb_build_object($1::text, $2::boolean)", {id, *on ? "true" : "false"});
        ansekai::site::load(database);

        return page();
    }

    // A code the admin types, as Paddle has it. Whether the plan may be sold for it is decided when it is saved
    Response show_price(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        std::string environment = request.query_value("environment");
        std::string code = request.query_value("id");

        if (!known_environment(environment))
        {
            return error_response(400, "invalid_environment");
        }

        if (!prices::valid_code(code))
        {
            return error_response(404, "price_not_found");
        }

        std::optional<paddle::Place> place;
        auto price = look_up(environment, code, place);

        if (!price)
        {
            return price.error();
        }

        if (!*price)
        {
            return error_response(404, "price_not_found");
        }

        const Listed &told = **price;

        return {.body = json{{"id", code},
                             {"name", told.name},
                             {"cents", told.cents},
                             {"currency", told.currency},
                             {"interval", told.interval.empty() ? json(nullptr) : json(told.interval)},
                             {"frequency", told.frequency},
                             {"trial", prices::trial_json(told.trial)},
                             {"active", told.active}}
                            .dump()};
    }
} // namespace

/**
 * Add the routes of the page Plans
 */
void ansekai::billing::add_plan_routes(Router &router)
{
    router.add("GET", "/api/admin/plans", show_plans, RouteMode::Blocking);
    router.add("GET", "/api/admin/plans/price", show_price, RouteMode::Blocking);
    router.add("POST", "/api/admin/plans/change", change_words, RouteMode::Blocking);
    router.add("POST", "/api/admin/plans/stop", stop_plan, RouteMode::Blocking);
    router.add("POST", "/api/admin/plans/trial", turn_trial, RouteMode::Blocking);

    for (auto [path, read] : {std::pair<const char *, Reader>{"/api/admin/plans/create", create_plan}, {"/api/admin/plans/save", save_plan}, {"/api/admin/plans/sell", sell_plan},
                              {"/api/admin/plans/delete", delete_plan}})
    {
        router.add("POST", path, [read](const Request &request) { return run_change(request, read); }, RouteMode::Blocking);
        ansekai::site::critical::describe(path, [read](Database &database, const json &body, bool tr) { return words_of(database, body, tr, read); });
    }
}
