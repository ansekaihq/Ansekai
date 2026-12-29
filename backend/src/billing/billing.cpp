#include "ansekai/billing/billing.hpp"

#include "ansekai/auth/plan_store.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/counted.hpp"
#include "ansekai/billing/money.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/game_mail/ready.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/legal.hpp"
#include "ansekai/site/notify.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/shared.hpp"
#include "ansekai/usage/spend.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <format>
#include <iterator>
#include <iostream>
#include <mutex>
#include <optional>
#include <semaphore>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;
namespace counted = ansekai::billing::counted;
namespace paddle = ansekai::billing::paddle;

/**
 * Constants
 */
constexpr int64_t kMinimumCents = 100; // Less waits for the next week, a charge of a few cents costs more than it brings
constexpr std::array<int64_t, 3> kTopups = {1000, 2500, 5000}; // The amounts the panel offers to pick, any other in the range goes too
constexpr int64_t kMinTopup = 500;                             // Less costs more in fees than it brings
constexpr int64_t kMaxTopup = 1000000;                         // A stolen card can't put a fortune in at once
constexpr int kTopupsPerHour = 10;                             // Each is a transaction in Paddle, one account can't flood it
constexpr int kMaxChargeAttempts = 6;
constexpr int kPausesAfter = 2;            // Refusals of one charge before use above the plan stops until it is paid, a card fails once now and then
constexpr int kCallsPerHour = 20;          // Of one account to the customer pages and the checkout, each is a call to Paddle that everyone shares
constexpr int kPaddlePlaces = 3;           // Requests that wait for Paddle at once, each holds a thread of the server
constexpr int kRetriesPerHour = 3;         // Of a charge that failed, by the developer
constexpr std::chrono::hours kOldPriceFor(24); // A checkout opened before a price was replaced still ends well this long
constexpr size_t kPaymentsNoteMax = 500; // The note of the checkout while payments are off, a few sentences
constexpr std::chrono::minutes kOffersFor(10); // Prices and trials are read from Paddle, a change there shows on the site after this
constexpr std::chrono::minutes kOffersAgain(1);  // After Paddle didn't answer
constexpr std::chrono::seconds kOffersWait(2);   // The first who ask wait this long for a Paddle that is quick
constexpr int kOffersWaiting = 2;                // And no more than these, everybody else goes on without prices
constexpr std::chrono::seconds kRunEvery(5);
constexpr std::array<std::string_view, 12> kMonthNames = {"January", "February", "March", "April", "May", "June",
                                                          "July", "August", "September", "October", "November", "December"};

// Subscriptions in these states keep their plan, a payment that failed gets the days Paddle gives it to try again
#define ANSEKAI_RUNNING "('active', 'trialing', 'past_due')"
#define ANSEKAI_SUBSCRIPTION_COLUMNS "id, status, plan, billing_interval, to_char(period_ends_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
                                     "to_char(cancel_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
                                     "CASE WHEN paid_until > now() THEN paid_plan END, to_char(paid_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
                                     "to_char(started_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), to_char(period_starts_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

namespace
{
    struct Price
    {
        std::string plan;
        std::string interval; // month or year
        std::string id;
        std::string again = {}; // The same price without its trial, for an account that had a subscription before; empty when there is none
        int64_t replaced_at = 0; // Seconds since 1970 when the admin stopped selling it, 0 for one that is sold and for one from before this was kept
    };

    // A Paddle account of one environment, the sandbox to try and production to sell
    struct Account
    {
        std::string environment;
        std::string client_token;
        std::string webhook_secret;
        std::string usage_product;
        std::vector<Price> env_prices; // Sold until the admin picks prices on the admin side
        bool keys = false;             // An API key and a webhook secret, the prices come on top
    };

    struct Settings
    {
        std::chrono::seconds usage_every{600};
        std::chrono::seconds check_every{3600};
        std::chrono::seconds week{7 * 24 * 3600};
        Account sandbox;
        Account production;
    };

    Settings settings;
    std::atomic<int> refused_webhooks{0};
    std::atomic<int64_t> refusals_checked_at{0};

    // Anyone can send five webhooks that are refused, only a secret that is really wrong leaves Paddle with notifications it tries again.
    // Paddle is asked at most every ten minutes, a flood of fakes doesn't become a flood of calls
    bool paddle_is_waiting(int64_t now)
    {
        constexpr int64_t kCheckEvery = 600;
        int64_t last = refusals_checked_at.load();

        if (now - last < kCheckEvery || !refusals_checked_at.compare_exchange_strong(last, now))
        {
            return false;
        }

        auto waiting = paddle::call("GET", "/notifications?status=needs_retry&per_page=1");

        return waiting.status == 200 && waiting.body.is_array() && !waiting.body.empty();
    }

    // The account of the environment in use, the admin switches it on the admin side
    const Account &account()
    {
        return paddle::environment() == "production" ? settings.production : settings.sandbox;
    }

    // What Paddle sells each price for now: its amount, currency and free trial, read from Paddle so the site never tells another price
    // A thread of its own reads them: a Paddle that hangs holds that one and never those that answer the site
    std::mutex offers_mutex;
    std::condition_variable_any offers_asked;
    std::condition_variable_any offers_read;
    json offers = nullptr;
    std::string offers_environment; // The prices of the sandbox are not those of production
    std::string offers_tried;       // The environment that was read last, whether it answered or not
    std::chrono::steady_clock::time_point offers_until;
    uint64_t offers_changed = 0;    // Goes up when the admin picks other prices, a read from before that isn't kept
    bool offers_wanted = false;
    int offers_waiting = 0;

    // A subscription of an account as this server keeps it
    struct Subscription
    {
        std::string id;
        std::string status;
        std::string plan;
        std::string interval;
        std::string period_ends_at;
        std::string cancel_at;
        std::string paid_plan; // Empty unless a dearer plan is still paid for
        std::string paid_until;
        std::string started_at; // The first day of the subscription, a trial included
        std::string period_starts_at;
    };

    std::string text(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::string value_or_empty(const ansekai::db::Value &value)
    {
        return value.value_or("");
    }

    ansekai::db::Value nullable(const std::string &text)
    {
        return text.empty() ? ansekai::db::Value() : ansekai::db::Value(text);
    }

    // What a plan costs a month decides which way a change goes, a plan that isn't known is below every plan
    std::pair<int64_t, std::string> rank(const std::string &plan)
    {
        return ansekai::auth::plan_rank(plan);
    }

    // Prices as they are kept in the settings, an entry that isn't one is left
    std::vector<Price> prices_from(const json &list)
    {
        std::vector<Price> prices;

        for (const auto &item : list.is_array() ? list : json::array())
        {
            Price price{text(item, "plan"), text(item, "interval"), text(item, "id"), text(item, "again"),
                        item.contains("replacedAt") && item["replacedAt"].is_number_integer() ? item["replacedAt"].get<int64_t>() : 0};

            if (!price.plan.empty() && !price.interval.empty() && price.id.starts_with("pri_"))
            {
                prices.push_back(std::move(price));
            }
        }

        return prices;
    }

    json prices_json(const std::vector<Price> &prices)
    {
        json list = json::array();

        for (const auto &price : prices)
        {
            list.push_back({{"plan", price.plan}, {"interval", price.interval}, {"id", price.id}, {"again", price.again}});

            if (price.replaced_at != 0)
            {
                list.back()["replacedAt"] = price.replaced_at;
            }
        }

        return list;
    }

    // What the admin picked for one environment, null when it picked nothing
    json picked_prices(const std::string &environment)
    {
        json stored = ansekai::core::parse_json(ansekai::site::settings()->prices);

        return stored.is_object() && stored.contains(environment) && stored[environment].is_object() ? stored[environment] : json(nullptr);
    }

    // The prices an environment sells: those the admin picked, the ones of the env file until then. A copy, the admin can change them meanwhile
    std::vector<Price> prices_of(const Account &account)
    {
        json picked = picked_prices(account.environment);
        auto sold = picked.is_null() ? std::vector<Price>{} : prices_from(picked.value("sell", json::array()));

        return sold.empty() ? account.env_prices : sold;
    }

    std::vector<Price> prices()
    {
        return prices_of(account());
    }

    // An environment sells when its keys are there and it has prices
    bool configured(const Account &account)
    {
        return account.keys && !prices_of(account).empty();
    }

    std::optional<Price> price_of(const std::string &plan, const std::string &interval)
    {
        for (auto &price : prices())
        {
            if (price.plan == plan && price.interval == interval)
            {
                return price;
            }
        }

        return std::nullopt;
    }

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // Is a price sold now, or was it until a moment ago: only those start a subscription, whatever the browser gives Paddle
    bool still_sold(const Price &price)
    {
        auto sold = prices();

        return std::ranges::any_of(sold, [&](const Price &other) { return other.id == price.id; }) ||
               now_seconds() - price.replaced_at < std::chrono::duration_cast<std::chrono::seconds>(kOldPriceFor).count();
    }

    // A price a subscription runs on: one sold now, or one sold before that the admin replaced, its subscriptions keep their plan
    std::optional<Price> price_by_id(const std::string &id)
    {
        auto sold = prices();
        json picked = picked_prices(account().environment);

        if (!picked.is_null())
        {
            std::ranges::move(prices_from(picked.value("old", json::array())), std::back_inserter(sold));
        }

        for (auto &price : sold)
        {
            if (price.id == id || (!price.again.empty() && price.again == id))
            {
                return price;
            }
        }

        return std::nullopt;
    }

    std::vector<Price> parse_prices(const std::string &text)
    {
        std::vector<Price> prices;
        std::size_t start = 0;

        while (start < text.size())
        {
            std::size_t end = text.find(',', start);
            std::string entry = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            std::size_t first = entry.find(':');
            std::size_t second = first == std::string::npos ? std::string::npos : entry.find(':', first + 1);
            std::size_t third = second == std::string::npos ? std::string::npos : entry.find(':', second + 1);

            start = end == std::string::npos ? text.size() : end + 1;

            if (second == std::string::npos)
            {
                throw std::runtime_error("ANSEKAI_PADDLE_PRICES takes plan:interval:price_id split by commas, " + entry + " isn't one");
            }

            // A fourth part is the same price without the trial, the checkout of an account that had a subscription takes it
            Price price{entry.substr(0, first), entry.substr(first + 1, second - first - 1), entry.substr(second + 1, third == std::string::npos ? std::string::npos : third - second - 1),
                        third == std::string::npos ? "" : entry.substr(third + 1)};

            if (!ansekai::auth::choosable_plan(price.plan) || !ansekai::auth::paid_plan(price.plan) || (price.interval != "month" && price.interval != "year") || !price.id.starts_with("pri_") ||
                (!price.again.empty() && !price.again.starts_with("pri_")))
            {
                throw std::runtime_error("ANSEKAI_PADDLE_PRICES has " + entry + ", a paid plan with month or year and a price id of Paddle is wanted");
            }

            prices.push_back(std::move(price));
        }

        return prices;
    }

    json current_offers();

    // Is the free trial of a plan on, the admin turns it off on the admin side; the trial itself and its length are part of the price in Paddle
    bool trial_on(const std::string &plan)
    {
        json trials = ansekai::core::parse_json(ansekai::site::settings()->trials);

        return !trials.is_object() || !trials.contains(plan) || !trials[plan].is_boolean() || trials[plan].get<bool>();
    }

    // The offers as one account or the landing sees them: no trial for a plan whose trial is off, or for an account that had a subscription
    json offers_for(bool trial_used)
    {
        json offers = current_offers();

        if (offers.is_object())
        {
            for (auto &[plan, by_interval] : offers.items())
            {
                for (auto &[interval, offer] : by_interval.items())
                {
                    if (trial_used || !trial_on(plan))
                    {
                        offer["trial"] = nullptr;
                    }
                }
            }
        }

        return offers;
    }

    // Did the account ever have a subscription in this environment: only its first one gets a trial
    bool had_subscription(Database &database, const std::string &user_id)
    {
        return !database.query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 AND environment = $2 LIMIT 1", {user_id, account().environment}).empty();
    }

// Another subscription b of the account began before the subscription s. The first one keeps its trial whatever comes next to it, two that began at the same
// moment go by their ids
#define ANSEKAI_BEGAN_BEFORE "SELECT 1 FROM billing_subscriptions b WHERE b.user_id = s.user_id AND b.environment = s.environment AND b.id <> s.id AND " \
                             "(COALESCE(b.started_at, b.updated_at), b.id) < (COALESCE(s.started_at, s.updated_at), s.id)"

    // Every subscription of an account that runs. There is one, but two checkouts open at the same time make two. The first is the one that goes on and can be charged
    std::vector<Subscription> running_subscriptions(Database &database, const std::string &user_id)
    {
        std::vector<Subscription> running;

        for (const auto &row : database.query("SELECT " ANSEKAI_SUBSCRIPTION_COLUMNS " FROM billing_subscriptions WHERE user_id = $1 AND environment = $2 AND status IN " ANSEKAI_RUNNING
                                              " ORDER BY status = 'active' DESC, cancel_at IS NULL DESC, started_at, id",
                                              {user_id, account().environment}))
        {
            running.push_back({*row[0], *row[1], *row[2], *row[3], value_or_empty(row[4]), value_or_empty(row[5]), value_or_empty(row[6]), value_or_empty(row[7]),
                               value_or_empty(row[8]), value_or_empty(row[9])});
        }

        // Of two that are alike the dearer one is what the account has, it is the one the panel shows
        std::ranges::stable_sort(running,
                                 [](const Subscription &one, const Subscription &other)
                                 {
                                     auto order = [](const Subscription &item) { return std::pair(item.status != "active", !item.cancel_at.empty()); };

                                     return order(one) != order(other) ? order(one) < order(other) : rank(one.plan) > rank(other.plan);
                                 });

        return running;
    }

    std::optional<Subscription> running_subscription(Database &database, const std::string &user_id)
    {
        auto running = running_subscriptions(database, user_id);

        return running.empty() ? std::nullopt : std::optional(running.front());
    }

    json subscription_json(const Subscription &subscription)
    {
        auto or_null = [](const std::string &text) { return text.empty() ? json(nullptr) : json(text); };

        return {{"id", subscription.id},
                {"status", subscription.status},
                {"plan", subscription.plan},
                {"interval", subscription.interval},
                {"startedAt", or_null(subscription.started_at)},
                {"periodStartsAt", or_null(subscription.period_starts_at)},
                {"periodEndsAt", or_null(subscription.period_ends_at)},
                {"cancelAt", or_null(subscription.cancel_at)},
                {"paidPlan", or_null(subscription.paid_plan)},
                {"paidUntil", subscription.paid_plan.empty() ? json(nullptr) : or_null(subscription.paid_until)}};
    }

    // The plan the subscriptions of an account give it: the best one that runs in the environment in use, a dearer plan still paid for counts,
    // none that runs means the free plan, a gift that runs counts like a subscription. An account that never had a subscription in any environment
    // nor a gift keeps its plan from before gifts
    std::optional<std::string> settle_account(Database &database, const std::string &user_id)
    {
        // The account is held before its subscriptions and gifts are read: an end and a gift at the same time each see what the other did, whoever comes last.
        // Not as strongly as FOR UPDATE, a row that names the account and was just written would make two of these wait for each other
        auto current = database.query("SELECT plan FROM users WHERE id = $1 FOR NO KEY UPDATE", {user_id});

        if (database.query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 UNION ALL SELECT 1 FROM plan_gifts WHERE user_id = $1 LIMIT 1", {user_id}).empty())
        {
            return std::nullopt;
        }

        // The clock and not now(), which is when this transaction began: a gift that was given while it waited for the account would lie ahead of it
        auto rows = database.query("SELECT plan, status, CASE WHEN paid_until > clock_timestamp() THEN paid_plan END FROM billing_subscriptions WHERE user_id = $1 AND environment = $2",
                                   {user_id, account().environment});

        std::string best = "solo";

        for (const auto &row : rows)
        {
            const std::string &status = *row[1];

            if (status != "active" && status != "trialing" && status != "past_due")
            {
                continue;
            }

            std::string plan = row[2] && rank(*row[2]) > rank(*row[0]) ? *row[2] : *row[0];

            if (rank(plan) > rank(best))
            {
                best = plan;
            }
        }

        for (const auto &row : database.query("SELECT plan FROM plan_gifts WHERE user_id = $1 AND starts_at <= clock_timestamp() AND ends_at > clock_timestamp()", {user_id}))
        {
            if (rank(*row[0]) > rank(best))
            {
                best = *row[0];
            }
        }

        // The admin gave this account everything, a subscription doesn't take it away
        if (current.empty() || *current.front()[0] == best || *current.front()[0] == ansekai::auth::kUnlimited)
        {
            return std::nullopt;
        }

        database.query("UPDATE users SET plan = $1, account_revision = account_revision + 1 WHERE id = $2", {best, user_id});

        return best;
    }

    // What follows a new plan, after its transaction is kept: loops take its limits, the home servers hear it, the owner gets a mail unless it hears of it
    // some other way
    void announce(Database &database, const std::vector<std::pair<std::string, std::string>> &changed, bool by_mail = true)
    {
        for (const auto &[user_id, plan] : changed)
        {
            // Games above the game limit of the new plan are locked, or let go when the plan grew: before the homes hear the account
            ansekai::games::enforce_game_limit(database, user_id);
            ansekai::loops::apply_plan(user_id);
            ansekai::game_mail::try_again(database, user_id); // The day of the new plan may have room for what waits
            ansekai::network::homes::push_user(database, user_id);

            if (by_mail)
            {
                ansekai::mail::send_to_user(database, user_id, ansekai::mail::templates::kPlanChanged, {{"plan", ansekai::auth::plan_label(plan)}});
            }
        }
    }

    // What the checkout of an account carries: this server gave this customer to this account
    std::string checkout_proof(const std::string &user_id, const std::string &customer)
    {
        return ansekai::auth::hmac_sha256_hex(account().webhook_secret, "checkout:" + user_id + ":" + customer);
    }

    // Why the last subscription of this thread was left, the admin hears it once its event is kept
    thread_local std::string left_subscription;
    thread_local std::string second_subscription; // And one that came next to another

    void tell_left()
    {
        if (std::string second = std::exchange(second_subscription, {}); !second.empty())
        {
            ansekai::site::alerts::tell("An account has two subscriptions", second);
        }

        if (std::string left = std::exchange(left_subscription, {}); !left.empty())
        {
            ansekai::site::alerts::tell("A subscription came that belongs to nobody", left);
        }
    }

    // Keep a subscription as Paddle sent it, an older copy than the one kept is left: events can come out of order
    // Gives the account it belongs to, nothing for a subscription this server can't place
    std::optional<std::string> store_subscription(Database &database, const json &subscription)
    {
        std::string id = text(subscription, "id");
        std::string status = text(subscription, "status");
        std::string customer = text(subscription, "customer_id");
        std::string updated = text(subscription, "updated_at");
        std::optional<Price> price;

        if (subscription.contains("items") && subscription["items"].is_array())
        {
            for (const auto &item : subscription["items"])
            {
                if (item.is_object() && item.contains("price") && !price)
                {
                    price = price_by_id(text(item["price"], "id"));
                }
            }
        }

        if (id.empty() || status.empty() || customer.empty() || updated.empty() || !price)
        {
            std::cerr << "a subscription of Paddle that isn't one of these plans was left: " << (id.empty() ? "no id" : id) << std::endl;
            return std::nullopt;
        }

        // The customer was made by this server for an account. What the browser gives Paddle proves nothing: a checkout opened by hand can carry
        // any customer and any account, so a new subscription also shows what this server gave to its checkout
        auto known = database.query("SELECT user_id FROM billing_subscriptions WHERE id = $1", {id});
        auto owner = known.empty() ? database.query("SELECT user_id FROM billing_customers WHERE customer_id = $1", {customer}) : known;
        std::string user_id = owner.empty() ? "" : *owner.front()[0];

        if (known.empty())
        {
            const json carried = subscription.contains("custom_data") && subscription["custom_data"].is_object() ? subscription["custom_data"] : json::object();
            const char *problem = user_id.empty()                                                                             ? "its customer belongs to no account"
                                  : !ansekai::auth::same_text(text(carried, "proof"), checkout_proof(user_id, customer)) ? "it came from no checkout of this server"
                                  : !still_sold(*price)                                                                  ? "its price isn't sold anymore"
                                                                                                                         : nullptr;

            if (problem != nullptr)
            {
                std::cerr << "subscription " << id << " was left: " << problem << std::endl;
                left_subscription = std::format("{} of customer {} with the price {}: {}. Look at it in Paddle, nobody has the plan of it.", id, customer, price->id, problem);
                return std::nullopt;
            }
        }

        // A delete of the plan waits until this is kept and then counts it. One that came first changes nothing here: what somebody pays for is kept, a deleted plan
        // has its limits too
        static_cast<void>(ansekai::auth::plan_store::hold(database, price->plan));

        const json period = subscription.value("current_billing_period", json(nullptr));
        const json scheduled = subscription.value("scheduled_change", json(nullptr));
        std::string cancel_at = text(scheduled, "action") == "cancel" ? text(scheduled, "effective_at") : "";

        auto stored = database.query("INSERT INTO billing_subscriptions (id, user_id, customer_id, status, plan, billing_interval, period_ends_at, cancel_at, updated_at, "
                                     "started_at, period_starts_at, environment) "
                                     "VALUES ($1, $2, $3, $4, $5, $6, $7::timestamptz, $8::timestamptz, $9::timestamptz, $10::timestamptz, $11::timestamptz, $12) "
                                     "ON CONFLICT (id) DO UPDATE SET status = EXCLUDED.status, plan = EXCLUDED.plan, billing_interval = EXCLUDED.billing_interval, "
                                     "period_ends_at = EXCLUDED.period_ends_at, cancel_at = EXCLUDED.cancel_at, updated_at = EXCLUDED.updated_at, "
                                     "started_at = COALESCE(EXCLUDED.started_at, billing_subscriptions.started_at), period_starts_at = EXCLUDED.period_starts_at, "
                                     "was_past_due = EXCLUDED.status = 'past_due' OR (EXCLUDED.status NOT IN ('active', 'trialing') AND "
                                     "(billing_subscriptions.status = 'past_due' OR billing_subscriptions.was_past_due)) "
                                     "WHERE billing_subscriptions.updated_at <= EXCLUDED.updated_at RETURNING user_id",
                                     {id, user_id, customer, status, price->plan, price->interval, nullable(text(period, "ends_at")), nullable(cancel_at), updated,
                                      nullable(text(subscription, "started_at")), nullable(text(period, "starts_at")), account().environment});

        if (stored.empty())
        {
            return std::nullopt;
        }

        // Two checkouts that were open at once: both are paid for, the account keeps the better plan
        if (known.empty() && (status == "active" || status == "trialing" || status == "past_due"))
        {
            for (const Subscription &other : running_subscriptions(database, user_id))
            {
                if (other.id != id)
                {
                    second_subscription = std::format("Subscription {} came while {} runs, both of account {}. A cancel on its page ends both; give one of them back in Paddle.", id, other.id,
                                                      user_id);
                    break;
                }
            }
        }

        // A subscription that ended pays for nothing anymore
        if (status == "canceled" || status == "paused")
        {
            database.query("UPDATE billing_subscriptions SET paid_plan = NULL, paid_until = NULL WHERE id = $1", {id});
        }

        return user_id;
    }

    // Keep what Paddle answered to a change and move the account to the plan that follows from it
    json rules_for(Database &database, const std::string &user_id);

    // Write the rules of an account again, true when they changed. The caller holds the account
    bool write_rules(Database &database, const std::string &user_id)
    {
        return !database.query("UPDATE users SET spend_rules = $2::jsonb, account_revision = account_revision + 1 WHERE id = $1 AND spend_rules <> $2::jsonb RETURNING id",
                               {user_id, rules_for(database, user_id).dump()})
                    .empty();
    }

    // Write the rules of an account again and tell the homes of its games when they changed
    // Write the rules of an account in a transaction of its own, true when they changed
    bool rewrite_rules(Database &database, const std::string &user_id)
    {
        const bool inside = database.transaction_depth > 0;

        while (true)
        {
            {
                Transaction transaction(database);

                // Read and written with the account held: rules from before a top-up never land on those from after it
                // One that was deleted since somebody made a list of them has none
                if (database.query("SELECT 1 FROM users WHERE id = $1 FOR NO KEY UPDATE", {user_id}).empty())
                {
                    return false;
                }

                bool changed = write_rules(database, user_id);

                if (inside || !counted::lacks_rows())
                {
                    transaction.commit();
                    return changed;
                }
            }

            // ScyllaDB has to say something first and isn't asked while the account is held. What was written without that is undone, nobody hears of it
            counted::ask_rows();
        }
    }

    void refresh_rules(Database &database, const std::string &user_id)
    {
        if (rewrite_rules(database, user_id))
        {
            ansekai::network::homes::push_user(database, user_id);
        }
    }

    void look_at_trial(Database &database, const json &subscription);

    void take_answer(Database &database, const json &subscription)
    {
        std::vector<std::pair<std::string, std::string>> changed;
        std::optional<std::string> owner;

        {
            Transaction transaction(database);

            if ((owner = store_subscription(database, subscription)))
            {
                if (auto plan = settle_account(database, *owner))
                {
                    changed.emplace_back(*owner, *plan);
                }
            }

            transaction.commit();
        }

        tell_left();

        if (owner)
        {
            refresh_rules(database, *owner);
        }

        announce(database, changed);

        if (owner)
        {
            look_at_trial(database, subscription);
        }
    }

    // Subscriptions whose trial may have to end, by id. The billing thread asks Paddle, a request never waits for that
    std::mutex trials_mutex;
    std::map<std::string, json> trials_seen;

    void look_at_trial(Database &, const json &subscription)
    {
        if (text(subscription, "status") == "trialing")
        {
            std::scoped_lock lock(trials_mutex);

            trials_seen[text(subscription, "id")] = subscription;
        }
    }

    // A trial is for the first subscription of an account. A later one that came in its trial, like through a checkout opened by hand with
    // the price that has one, is activated at once: Paddle charges it now. The answer comes back here as a subscription that is active.
    // One that was canceled ends by itself and is never charged for it
    void end_second_trial(Database &database, const json &subscription)
    {
        std::string id = text(subscription, "id");
        std::optional<Price> price;

        for (const auto &item : subscription.value("items", json::array()))
        {
            price = price ? price : price_by_id(text(item.value("price", json::object()), "id"));
        }

        // A trial of a plan whose trial the admin turned off ends the same way
        auto kept = database.query("SELECT EXISTS (" ANSEKAI_BEGAN_BEFORE ") FROM billing_subscriptions s WHERE s.id = $1 AND s.status = 'trialing' AND s.cancel_at IS NULL", {id});

        if (kept.empty() || (*kept.front()[0] != "t" && (!price || trial_on(price->plan))))
        {
            return;
        }

        auto answer = paddle::call("POST", "/subscriptions/" + id + "/activate");

        if (answer.status / 100 == 2 && answer.body.is_object() && text(answer.body, "status") != "trialing")
        {
            take_answer(database, answer.body);
            return;
        }

        // A second event of the same subscription may come after it was activated already, only one still in its trial is a problem
        auto now = paddle::call("GET", "/subscriptions/" + id);

        if (now.status != 200 || text(now.body, "status") != "trialing")
        {
            return;
        }

        // A card that takes a trial and no payment gets no plan for it: the subscription ends now. Any other no of Paddle isn't the fault of the buyer,
        // the admin hears of it and the hourly look tries again
        if (text(answer.body, "code") == "subscription_payment_declined")
        {
            auto ended = paddle::call("POST", "/subscriptions/" + id + "/cancel", {{"effective_from", "immediately"}});

            if (ended.status == 200 && ended.body.is_object())
            {
                std::cerr << "subscription " << id << " was a second trial that couldn't be paid, it ended" << std::endl;
                take_answer(database, ended.body);
                return;
            }
        }

        ansekai::site::alerts::tell("A second trial couldn't be ended", "subscription " + id + " of an account that had one before: " + paddle::problem(answer));
    }

    std::string percent_encode(std::string_view text)
    {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;

        for (unsigned char c : text)
        {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            {
                out += static_cast<char>(c);
            }
            else
            {
                out += '%';
                out += kHex[c >> 4];
                out += kHex[c & 15];
            }
        }

        return out;
    }

    // The customer of Paddle for an account, made the first time; Paddle already knows an email that bought before
    std::optional<std::string> customer_of(Database &database, const ansekai::auth::User &user)
    {
        auto known = database.query("SELECT customer_id FROM billing_customers WHERE user_id = $1 AND environment = $2", {user.id, account().environment});

        if (!known.empty())
        {
            return *known.front()[0];
        }

        auto made = paddle::call("POST", "/customers", {{"email", user.email}, {"name", user.display_name}, {"custom_data", {{"user_id", user.id}}}});
        std::string customer;

        if (made.status == 201 || made.status == 200)
        {
            customer = text(made.body, "id");
        }
        else if (made.status == 409)
        {
            auto found = paddle::call("GET", "/customers?email=" + percent_encode(user.email));

            if (found.status == 200 && found.body.is_array() && !found.body.empty())
            {
                customer = text(found.body.front(), "id");
            }
        }

        if (customer.empty())
        {
            return std::nullopt;
        }

        // Two calls at once make one, and a customer of another account stays with it: an email that moved from one account to another
        database.query("INSERT INTO billing_customers (user_id, customer_id, environment) VALUES ($1, $2, $3) ON CONFLICT DO NOTHING", {user.id, customer, account().environment});

        auto kept = database.query("SELECT customer_id FROM billing_customers WHERE user_id = $1 AND environment = $2", {user.id, account().environment});

        if (kept.empty())
        {
            ansekai::site::alerts::tell("An account can't pay", "Paddle knows the email of account " + user.id + " as customer " + customer + ", which belongs to another account here");
            return std::nullopt;
        }

        return *kept.front()[0];
    }

    // Calls of one account that reach Paddle: its limit of calls is one for all accounts, the weekly charges among them
    bool may_call(const std::string &user_id, const std::string &what, int per_hour)
    {
        static ansekai::limits::Limiter limiter;

        return limiter.check(what + " " + user_id, {.rules = {{ansekai::limits::Scope::SameIp, 3600, per_hour, 0}}, .allow = {}, .block = {}}, "127.0.0.1").status == 0;
    }

    // A call to Paddle takes up to 20 seconds when it hangs, and each of these requests holds a thread that serves everybody. So many wait at once, the next
    // one is told to come back; nothing of the account counted for it yet
    std::counting_semaphore<kPaddlePlaces> paddle_places(kPaddlePlaces);

    struct PaddlePlace
    {
        bool taken = paddle_places.try_acquire();

        PaddlePlace() = default;
        PaddlePlace(const PaddlePlace &) = delete;
        PaddlePlace &operator=(const PaddlePlace &) = delete;

        ~PaddlePlace()
        {
            if (taken)
            {
                paddle_places.release();
            }
        }
    };

    Response paddle_busy()
    {
        return {.status = 503,
                .body = json{{"error", "paddle_busy"}, {"message", "Paddle takes long to answer right now. Try again in a minute."}}.dump(),
                .headers = {{"Retry-After", "30"}}};
    }

    Response paddle_failed(const paddle::Answer &answer)
    {
        return {.status = 502, .body = json{{"error", "paddle_error"}, {"message", paddle::problem(answer)}}.dump()};
    }

    // The account, its plan and interval from a request of the panel, or what to answer instead
    struct Choice
    {
        ansekai::auth::User user;
        Price price;
    };

    std::variant<Choice, Response> read_choice(const Request &request)
    {
        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto price = price_of(text(body, "plan"), text(body, "interval"));

        if (!price)
        {
            return error_response(400, "invalid_plan");
        }

        // Every purchase takes the terms and the refund policy again, the box is ticked or nothing is sold
        if (!ansekai::site::accepted_terms(body))
        {
            return error_response(400, "terms_required");
        }

        return Choice{*user, *price};
    }

    // Ask Paddle what an environment sells its prices for, nothing when one of them didn't come
    std::optional<json> read_offers(const std::string &environment, const std::vector<Price> &sold)
    {
        json read = json::object();

        for (const auto &price : sold)
        {
            auto answer = paddle::call_in(environment, "GET", "/prices/" + price.id);

            if (answer.status != 200)
            {
                return std::nullopt;
            }

            const json unit = answer.body.value("unit_price", json::object());
            const json trial = answer.body.value("trial_period", json(nullptr));
            json offer = {{"cents", std::stoll(text(unit, "amount").empty() ? "0" : text(unit, "amount"))}, {"currency", text(unit, "currency_code")}, {"trial", nullptr}};

            if (trial.is_object() && trial.value("frequency", 0) > 0)
            {
                offer["trial"] = {{"interval", text(trial, "interval")}, {"frequency", trial.value("frequency", 0)}};
            }

            read[price.plan][price.interval] = offer;
        }

        return read;
    }

    // Read the prices whenever someone asked for them and the ones here are too old
    void keep_offers(std::stop_token stop)
    {
        std::unique_lock lock(offers_mutex);

        while (offers_asked.wait(lock, stop, [] { return offers_wanted; }))
        {
            std::string environment = account().environment;
            uint64_t changed = offers_changed;
            std::optional<json> read;

            lock.unlock();

            try
            {
                read = read_offers(environment, prices());
            }
            catch (const std::exception &error)
            {
                std::cerr << "reading the prices of Paddle failed: " << error.what() << std::endl;
            }

            lock.lock();

            // The admin picked others meanwhile, those are read now
            if (changed != offers_changed || environment != account().environment)
            {
                continue;
            }

            if (read)
            {
                offers = std::move(*read);
                offers_environment = environment;
            }

            offers_tried = environment;
            offers_until = std::chrono::steady_clock::now() + (read ? kOffersFor : kOffersAgain);
            offers_wanted = false;
            offers_read.notify_all();
        }
    }

    // The prices of Paddle as they were read last, null while there are none. Old ones are read again behind this, so nobody waits for that
    json current_offers()
    {
        std::unique_lock lock(offers_mutex);
        std::string environment = account().environment;
        auto fresh = [&] { return offers_tried == environment && std::chrono::steady_clock::now() < offers_until; };
        auto known = [&] { return !offers.is_null() && offers_environment == environment; };

        if (!fresh())
        {
            offers_wanted = true;
            offers_asked.notify_one();

            if (!known() && offers_waiting < kOffersWaiting)
            {
                offers_waiting++;
                offers_read.wait_for(lock, kOffersWait, fresh);
                offers_waiting--;
            }
        }

        return known() ? offers : json(nullptr);
    }

    // What the site sells and for how much, for the pricing of the landing: no account needed, nothing of anyone in it
    Response public_offers(const Request &)
    {
        if (!ansekai::billing::enabled())
        {
            return {.body = json{{"enabled", false}}.dump()};
        }

        json intervals = json::object();

        for (const auto &price : prices())
        {
            intervals[price.plan].push_back(price.interval);
        }

        return {.body = json{{"enabled", true}, {"intervals", intervals}, {"offers", offers_for(false)}}.dump()};
    }

    // What an account used above its plan and didn't pay
    struct Unpaid
    {
        int64_t cents = 0;      // All of it. An account with any gets nothing more above its plan
        int64_t taken_back = 0; // The payments it took back through its bank, only the bank gives them again
        bool asking = false;    // Paddle didn't answer a charge yet, it may be paid already
    };

    // Charges its card refused more than once or that found no subscription, and payments it took back. One that is sent again counts until Paddle
    // says it is paid, silence is no payment
    Unpaid unpaid_of(Database &database, const std::string &user_id)
    {
        auto row = database.query("SELECT COALESCE(sum(cents), 0), COALESCE(bool_or(status = 'unsure'), false), "
                                  "(SELECT COALESCE(sum(a.cents), 0) FROM billing_adjustments a WHERE a.user_id = $1 AND a.environment = $2 AND a.action = 'chargeback' "
                                  "AND a.status <> 'reversed' AND NOT EXISTS (SELECT 1 FROM billing_adjustments r WHERE r.transaction_id = a.transaction_id AND r.action = 'chargeback_reverse')) "
                                  "FROM overage_charges WHERE user_id = $1 AND environment = $2 AND (status = 'uncollectible' OR (status IN ('failed', 'unsure') AND attempts >= $3))",
                                  {user_id, account().environment, std::to_string(kPausesAfter)})
                       .front();
        int64_t taken_back = std::stoll(*row[2]);

        return {std::stoll(*row[0]) + taken_back, taken_back, *row[1] == "t"};
    }

    // What an account used this month that has a price, like the panel shows it
    int64_t used_this_month(const ansekai::usage::Standing &standing)
    {
        return std::max<int64_t>(standing.used - standing.free, 0);
    }

    // Where the account stands against its credit and overage limits, and the limit of each game
    json overage_json(Database &database, const std::string &user_id)
    {
        auto standing = ansekai::usage::standing_of(database, user_id);
        auto limit = database.query("SELECT overage_limit_cents FROM users WHERE id = $1", {user_id});
        auto subscription = running_subscription(database, user_id);
        json games = json::array();
        int64_t total = 0;
        Unpaid unpaid = unpaid_of(database, user_id);

        for (const auto &row : database.query("SELECT id, name, overage_limit_cents FROM games WHERE owner_id = $1 AND deleted_at IS NULL ORDER BY created_at", {user_id}))
        {
            games.push_back({{"id", *row[0]}, {"name", *row[1]}, {"limit", std::stoll(*row[2])}});
            total += std::stoll(*row[2]);
        }

        // Use from before payments were on is in neither number
        return {{"credit", standing.credit - standing.free},
                {"used", used_this_month(standing)},
                {"overage", standing.overage},
                {"reached", standing.reached},
                {"limit", limit.empty() ? 0 : std::stoll(*limit.front()[0])},
                {"gamesLimit", total},
                {"chargeable", subscription && subscription->status == "active"},
                {"byBalance", !subscription}, // Nothing goes to a card, the balance pays what is above the plan
                {"unpaid", unpaid.cents},
                {"takenBack", unpaid.taken_back},
                {"asking", unpaid.asking},
                {"games", games}};
    }

    // Overage limits in cents, a hundred thousand dollars is more than any game should need in a month
    constexpr int64_t kMaxLimitCents = 10'000'000;

    std::optional<int64_t> read_cents(const json &body, const char *name)
    {
        if (!body.is_object() || !body.contains(name) || !body[name].is_number_integer())
        {
            return std::nullopt;
        }

        int64_t cents = body[name].get<int64_t>();

        return cents >= 0 && cents <= kMaxLimitCents ? std::optional(cents) : std::nullopt;
    }

    void refresh_rules(Database &database, const std::string &user_id);
    std::optional<int64_t> add_charge(Database &database, const std::string &user_id, const char *reason);
    bool send_charge(Database &database, int64_t charge_id);
    int64_t last_month_cents(Database &database, const std::string &user_id);
    std::vector<int64_t> curve_of(Database &database, const std::string &user_id, const json &drawn);

    void keep_used(Database &database, const std::string &user_id);

    // The overage limit of the account: never under the limits of its games together
    Response set_account_limit(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        auto cents = read_cents(ansekai::core::parse_json(request.body), "cents");

        if (!ansekai::auth::is_json(request) || !cents)
        {
            return error_response(400, "invalid_limit");
        }

        auto &database = ansekai::db::thread_connection();

        {
            Transaction transaction(database);

            int64_t before = std::stoll(*database.query("SELECT overage_limit_cents FROM users WHERE id = $1 FOR NO KEY UPDATE", {user->id}).front()[0]);
            int64_t games = std::stoll(*database.query("SELECT COALESCE(sum(overage_limit_cents), 0) FROM games WHERE owner_id = $1 AND deleted_at IS NULL", {user->id}).front()[0]);

            if (*cents < games)
            {
                return {.status = 409, .body = json{{"error", "limit_below_games"}, {"games", games}}.dump()};
            }

            if (*cents < before)
            {
                keep_used(database, user->id);
            }

            database.query("UPDATE users SET overage_limit_cents = $2 WHERE id = $1", {user->id, std::to_string(*cents)});
            transaction.commit();
        }

        refresh_rules(database, user->id);

        return {.body = json{{"overage", overage_json(database, user->id)}}.dump()};
    }

    // The overage limit of one game: the games together never go over the limit of the account
    Response set_game_limit(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        json body = ansekai::core::parse_json(request.body);
        auto cents = read_cents(body, "cents");
        std::string game = text(body, "gameId");

        if (!ansekai::auth::is_json(request) || !cents || game.size() != 36)
        {
            return error_response(400, "invalid_limit");
        }

        auto &database = ansekai::db::thread_connection();

        {
            Transaction transaction(database);
            auto limit = database.query("SELECT overage_limit_cents FROM users WHERE id = $1 FOR NO KEY UPDATE", {user->id});

            // Only the owner decides what its money pays for
            if (database.query("SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {ansekai::db::id(game), user->id}).empty())
            {
                return error_response(404, "game_not_found");
            }

            int64_t account_limit = std::stoll(*limit.front()[0]);
            int64_t others = std::stoll(*database.query("SELECT COALESCE(sum(overage_limit_cents), 0) FROM games WHERE owner_id = $1 AND deleted_at IS NULL AND id <> $2",
                                                        {user->id, game})
                                             .front()[0]);

            if (others + *cents > account_limit)
            {
                return {.status = 409, .body = json{{"error", "limit_above_account"}, {"account", account_limit}, {"left", std::max<int64_t>(account_limit - others, 0)}}.dump()};
            }

            database.query("UPDATE games SET overage_limit_cents = $2 WHERE id = $1", {game, std::to_string(*cents)});
            transaction.commit();
        }

        refresh_rules(database, user->id);

        return {.body = json{{"overage", overage_json(database, user->id)}}.dump()};
    }

    // The balance an account paid ahead, in cents, under zero once its use went past it
    int64_t balance_of(Database &database, const std::string &user_id)
    {
        return std::stoll(*database.query("SELECT COALESCE(sum(cents), 0) FROM balance_entries WHERE user_id = $1 AND environment = $2", {user_id, account().environment})
                               .front()[0]);
    }

    json balance_json(Database &database, const std::string &user_id)
    {
        json topups = json::array();

        for (const auto &row : database.query("SELECT to_char(paid_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), cents, refunded_cents FROM balance_topups "
                                              "WHERE user_id = $1 AND environment = $2 AND status = 'paid' ORDER BY paid_at DESC LIMIT 20",
                                              {user_id, account().environment}))
        {
            topups.push_back({{"at", *row[0]}, {"cents", std::stoll(*row[1])}, {"refundedCents", std::stoll(*row[2])}});
        }

        // What nobody paid stands apart, the list of top-ups is what a refund goes by
        json gifts = json::array();

        for (const auto &row : database.query("SELECT to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), cents FROM balance_entries "
                                              "WHERE user_id = $1 AND environment = $2 AND kind = 'gift' ORDER BY id DESC LIMIT 20",
                                              {user_id, account().environment}))
        {
            gifts.push_back({{"at", *row[0]}, {"cents", std::stoll(*row[1])}});
        }

        auto stops = database.query("SELECT stop_regions_cents, stop_game_cents FROM users WHERE id = $1", {user_id});

        return {{"cents", balance_of(database, user_id)},
                {"stopRegionsCents", stops.empty() ? 0 : std::stoll(*stops.front()[0])},
                {"stopGameCents", stops.empty() ? 0 : std::stoll(*stops.front()[1])},
                {"amounts", kTopups},
                {"minCents", kMinTopup},
                {"maxCents", kMaxTopup},
                {"topups", topups},
                {"gifts", gifts}};
    }

    // Money paid ahead: Paddle gets a transaction of the amount and Paddle.js opens its checkout with it,
    // the webhook puts it on the balance once it is paid
    Response topup(const Request &request)
    {
        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        int64_t cents = body.contains("cents") && body["cents"].is_number_integer() ? body["cents"].get<int64_t>() : 0;

        if (cents < kMinTopup || cents > kMaxTopup)
        {
            return error_response(400, "invalid_amount");
        }

        if (!ansekai::site::accepted_terms(body))
        {
            return error_response(400, "terms_required");
        }

        if (user->email.empty())
        {
            return error_response(409, "email_required");
        }

        // The balance is sold under the product of usage, nothing can be sold without it
        if (account().usage_product.empty())
        {
            return error_response(503, "balance_unavailable");
        }

        auto &database = ansekai::db::thread_connection();

        if (std::stoll(*database.query("SELECT count(*) FROM balance_topups WHERE user_id = $1 AND created_at > now() - interval '1 hour'", {user->id}).front()[0]) >= kTopupsPerHour)
        {
            return error_response(429, "too_many_topups");
        }

        PaddlePlace place;

        if (!place.taken)
        {
            return paddle_busy();
        }

        // Counted before Paddle is asked: many at once don't all find the hour empty
        if (!may_call(user->id, "topup", kTopupsPerHour))
        {
            return error_response(429, "too_many_topups");
        }

        auto customer = customer_of(database, *user);

        if (!customer)
        {
            return error_response(502, "paddle_error");
        }

        json item = {{"quantity", 1},
                     {"price", {{"description", "Balance for Ansekai"},
                                {"name", "Balance"},
                                {"product_id", account().usage_product},
                                {"tax_mode", "account_setting"},
                                {"unit_price", {{"amount", std::to_string(cents)}, {"currency_code", "USD"}}}}}};
        auto answer = paddle::call("POST", "/transactions", {{"customer_id", *customer}, {"currency_code", "USD"}, {"items", json::array({item})}, {"custom_data", {{"user_id", user->id}, {"kind", "balance"}}}});
        std::string id = answer.body.is_object() ? text(answer.body, "id") : "";

        if ((answer.status != 200 && answer.status != 201) || id.empty())
        {
            return paddle_failed(answer);
        }

        database.query("INSERT INTO balance_topups (user_id, environment, transaction_id, cents) VALUES ($1, $2, $3, $4)",
                       {user->id, account().environment, id, std::to_string(cents)});
        ansekai::site::record_acceptance(database, user->id, user->email, "purchase", "balance:" + std::to_string(cents), request.peer);

        return {.body = json{{"transactionId", id}, {"customerId", *customer}}.dump()};
    }

    // A Solo game opens rooms in every region, the regions above the free ones count at the multiplier
    // It needs a balance to start, turned off it keeps the first region it picked
    Response set_extra_regions(const Request &request)
    {
        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        json body = ansekai::core::parse_json(request.body);
        auto user = ansekai::auth::request_user(request);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("on") || !body["on"].is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();
        std::string game = text(body, "gameId");
        bool on = body["on"].get<bool>();

        if (game.size() != 36 || !ansekai::games::find_game(database, user->id, game))
        {
            return error_response(404, "game_not_found");
        }

        if (user->plan != "solo")
        {
            return error_response(409, "has_plan");
        }

        // Starting takes more than where the regions stop, they would stop again at once
        if (on && balance_of(database, user->id) <= std::stoll(*database.query("SELECT stop_regions_cents FROM users WHERE id = $1", {user->id}).front()[0]))
        {
            return error_response(409, "balance_low");
        }

        database.query("UPDATE games SET extra_regions = $2 WHERE id = $1", {game, on ? "true" : "false"});
        refresh_rules(database, user->id);

        return {.body = json{{"extraRegions", on}}.dump()};
    }

    // Where Solo stops spending its balance: the regions above the free ones, then the game
    // Both keep some of it for a smooth stop, so they have a floor
    Response set_stops(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        auto user = ansekai::auth::request_user(request);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("regionsCents") || !body["regionsCents"].is_number_integer() ||
            !body.contains("gameCents") || !body["gameCents"].is_number_integer())
        {
            return error_response(400, "invalid_request");
        }

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        int64_t regions = body["regionsCents"].get<int64_t>();
        int64_t game = body["gameCents"].get<int64_t>();

        if (regions < 100 || game < 50 || regions > 100000 || game > 100000)
        {
            return error_response(400, "invalid_amount");
        }

        if (regions < game)
        {
            return error_response(400, "regions_below_game");
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE users SET stop_regions_cents = $2, stop_game_cents = $3 WHERE id = $1", {user->id, std::to_string(regions), std::to_string(game)});
        refresh_rules(database, user->id);

        return {.body = json{{"balance", balance_json(database, user->id)}}.dump()};
    }

    // The month of the account for the curve of the panel: what it had used each hour, where it stands now, the month before and the curve it follows
    Response spend(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();
        json samples = json::array();

        for (const auto &row : database.query("SELECT to_char(at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), used_cents FROM spend_samples "
                                              "WHERE user_id = $1 AND month = to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM') ORDER BY at",
                                              {user->id}))
        {
            samples.push_back({{"at", *row[0]}, {"cents", std::stoll(*row[1])}});
        }

        auto month = database.query("SELECT to_char(date_trunc('month', now() AT TIME ZONE 'UTC'), 'YYYY-MM-DD'), "
                                    "EXTRACT(DAY FROM date_trunc('month', now() AT TIME ZONE 'UTC') + interval '1 month' - interval '1 day')::int")
                         .front();
        json drawn = ansekai::site::notify::settings_of(database, user->id)[ansekai::site::notify::kSpendFast]["curve"];

        return {.body = json{{"monthStart", *month[0]},
                             {"days", std::stoi(*month[1])},
                             {"samples", samples},
                             {"usedCents", used_this_month(ansekai::usage::standing_of(database, user->id))},
                             {"lastMonthCents", last_month_cents(database, user->id)},
                             {"curve", curve_of(database, user->id, drawn)},
                             {"drawn", drawn.size() == 5}}
                            .dump()};
    }

    Response state(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::billing::enabled())
        {
            return {.body = json{{"enabled", false}, {"note", ansekai::site::settings()->payments_note}}.dump()};
        }

        auto &database = ansekai::db::thread_connection();
        auto running = running_subscriptions(database, user->id);
        json others = json::array();
        json intervals = json::object();
        json charges = json::array();

        // Paid for next to the first one, the panel says so
        for (std::size_t index = 1; index < running.size(); index++)
        {
            others.push_back(subscription_json(running[index]));
        }

        for (const auto &price : prices())
        {
            intervals[price.plan].push_back(price.interval);
        }

        for (const auto &row : database.query("SELECT to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), cents, status, reason, months::text, refunded_cents, "
                                              "transaction_id LIKE 'balance:%' FROM overage_charges "
                                              "WHERE user_id = $1 AND environment = $2 ORDER BY created_at DESC LIMIT 20",
                                              {user->id, account().environment}))
        {
            charges.push_back({{"at", *row[0]}, {"cents", std::stoll(*row[1])}, {"status", *row[2]}, {"reason", *row[3]}, {"months", json::parse(*row[4])},
                               {"refundedCents", std::stoll(*row[5])}, {"fromBalance", *row[6] == "t"}});
        }

        // A trial is for a first subscription, an account that had one sees the prices without it
        bool trial_used = had_subscription(database, user->id);
        json offers = offers_for(trial_used);

        return {.body = json{{"enabled", true},
                             {"environment", account().environment},
                             {"clientToken", account().client_token},
                             {"intervals", intervals},
                             {"offers", offers},
                             {"trialUsed", trial_used},
                             {"subscription", running.empty() ? json(nullptr) : subscription_json(running.front())},
                             {"otherSubscriptions", others},
                             {"charges", charges},
                             {"overage", overage_json(database, user->id)},
                             {"balance", balance_json(database, user->id)}}
                            .dump()};
    }

    // A first subscription: the customer of the account is made here, Paddle.js opens its checkout with it and the price
    // The webhook places the subscription by that customer, whatever the browser sends along
    Response checkout(const Request &request)
    {
        auto choice = read_choice(request);

        if (auto *refused = std::get_if<Response>(&choice))
        {
            return *refused;
        }

        auto &[user, price] = std::get<Choice>(choice);
        auto &database = ansekai::db::thread_connection();

        if (running_subscription(database, user.id))
        {
            return error_response(409, "already_subscribed");
        }

        // Paddle sends the invoice to an email, the admin is made without one and adds it on the admin side
        if (user.email.empty())
        {
            return error_response(409, "email_required");
        }

        // An account that has its customer needs no call
        std::optional<PaddlePlace> place;

        if (database.query("SELECT 1 FROM billing_customers WHERE user_id = $1 AND environment = $2", {user.id, account().environment}).empty() && !place.emplace().taken)
        {
            return paddle_busy();
        }

        if (!may_call(user.id, "checkout", kCallsPerHour))
        {
            return error_response(429, "rate_limited");
        }

        auto customer = customer_of(database, user);

        if (!customer)
        {
            return error_response(502, "paddle_error");
        }

        ansekai::site::record_acceptance(database, user.id, user.email, "purchase", price.plan + ":" + price.interval, request.peer);

        // A trial is for a first subscription, a later one takes the price without it; one opened with the trial anyway is activated by the webhook
        bool trial = trial_on(price.plan) && !had_subscription(database, user.id);

        return {.body = json{{"customerId", *customer}, {"priceId", !trial && !price.again.empty() ? price.again : price.id}, {"userId", user.id}, {"proof", checkout_proof(user.id, *customer)}, {"trial", trial}}.dump()};
    }

    // The card is good again: what was refused is charged once more now, and with it paid the use above the plan goes on
    Response retry_charges(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        auto &database = ansekai::db::thread_connection();
        auto subscription = running_subscription(database, user->id);

        if (!subscription || subscription->status != "active")
        {
            return error_response(409, "not_subscribed");
        }

        PaddlePlace place;

        if (!place.taken)
        {
            return paddle_busy();
        }

        if (!may_call(user->id, "retry", kRetriesPerHour))
        {
            return error_response(429, "rate_limited");
        }

        for (const auto &row : database.query("UPDATE overage_charges SET status = 'failed', attempts = CASE WHEN status = 'uncollectible' THEN $3 ELSE LEAST(attempts, $3) END, updated_at = now() "
                                              "WHERE user_id = $1 AND environment = $2 "
                                              "AND status IN ('failed', 'uncollectible') RETURNING id",
                                              {user->id, account().environment, std::to_string(kPausesAfter)}))
        {
            send_charge(database, std::stoll(*row[0]));
        }

        refresh_rules(database, user->id);

        return {.body = json{{"overage", overage_json(database, user->id)}}.dump()};
    }

    Response cancel(const Request &request, bool stop)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        auto &database = ansekai::db::thread_connection();
        auto running = running_subscriptions(database, user->id);

        if (running.empty())
        {
            return error_response(409, "not_subscribed");
        }

        PaddlePlace place;

        if (!place.taken)
        {
            return paddle_busy();
        }

        // What is owed above the plan is charged before the cancel, while the subscription surely takes a charge; under a dollar it waits
        // A charge that fails is tried again until the period ends, the cancel goes on anyway
        if (stop)
        {
            if (auto charge = add_charge(database, user->id, "cancel"))
            {
                send_charge(database, *charge);
            }
        }

        // A cancel waits for the end of the period, the plan stays until then; taking it back removes what Paddle has waiting
        // Every one that runs is canceled, a second one would be paid for on and on. Only one goes on when it is taken back
        std::optional<paddle::Answer> failed;

        if (!stop)
        {
            // The one the panel showed next to the button, or the first
            std::string wanted = text(ansekai::core::parse_json(request.body), "subscriptionId");
            auto shown = std::ranges::find(running, wanted, &Subscription::id);

            if (!wanted.empty() && shown == running.end())
            {
                return error_response(409, "not_subscribed");
            }

            running = {wanted.empty() ? running.front() : *shown};
        }

        for (const Subscription &subscription : running)
        {
            if (stop && !subscription.cancel_at.empty())
            {
                continue;
            }

            auto answer = stop ? paddle::call("POST", "/subscriptions/" + subscription.id + "/cancel", {{"effective_from", "next_billing_period"}})
                               : paddle::call("PATCH", "/subscriptions/" + subscription.id, {{"scheduled_change", nullptr}});

            if (answer.status != 200)
            {
                failed = answer;
                continue;
            }

            take_answer(database, answer.body);
        }

        if (failed)
        {
            return paddle_failed(*failed);
        }

        // Paddle may have ended it at once, then nothing runs anymore
        auto now = running_subscription(database, user->id);

        return {.body = json{{"subscription", now ? subscription_json(*now) : json(nullptr)}}.dump()};
    }

    // A page of Paddle where the customer changes the card and finds the invoices, the links only live a short time
    Response portal(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        auto &database = ansekai::db::thread_connection();
        auto customer = database.query("SELECT customer_id FROM billing_customers WHERE user_id = $1 AND environment = $2", {user->id, account().environment});

        if (customer.empty())
        {
            return error_response(409, "not_subscribed");
        }

        PaddlePlace place;

        if (!place.taken)
        {
            return paddle_busy();
        }

        if (!may_call(user->id, "portal", kCallsPerHour))
        {
            return error_response(429, "rate_limited");
        }

        json running = json::array();

        for (const Subscription &subscription : running_subscriptions(database, user->id))
        {
            running.push_back(subscription.id);
        }

        json body = running.empty() ? json::object() : json{{"subscription_ids", running}};
        auto session = paddle::call("POST", "/customers/" + *customer.front()[0] + "/portal-sessions", body);

        if (session.status != 201 && session.status != 200)
        {
            return paddle_failed(session);
        }

        const json urls = session.body.value("urls", json::object());
        const json general = urls.value("general", json::object());
        std::string payment;

        if (urls.contains("subscriptions") && urls["subscriptions"].is_array() && !urls["subscriptions"].empty())
        {
            payment = text(urls["subscriptions"].front(), "update_subscription_payment_method");
        }

        return {.body = json{{"url", text(general, "overview")}, {"paymentUrl", payment}}.dump()};
    }

    // An amount of Paddle in the smallest unit of its currency, it comes as text
    int64_t amount_of(const json &totals, const char *name)
    {
        std::string value = text(totals, name);

        return !value.empty() && value.find_first_not_of("-0123456789") == std::string::npos ? std::stoll(value) : 0;
    }

    // What came back of the charge of a transaction: approved refunds and chargebacks, less chargebacks that were reversed
    void refund_of(Database &database, const std::string &transaction_id)
    {
        database.query("UPDATE overage_charges SET refunded_cents = (SELECT COALESCE(sum(CASE WHEN action = 'chargeback_reverse' THEN -cents ELSE cents END), 0) "
                       "FROM billing_adjustments WHERE transaction_id = $1 AND ((action = 'refund' AND status = 'approved') OR action IN ('chargeback', 'chargeback_reverse'))), "
                       "updated_at = now() WHERE transaction_id = $1",
                       {transaction_id});
    }

    // Every completed payment is kept with what it was for and what it brought: Paddle pays out in one currency and tells it in payout_totals
    void keep_transaction(Database &database, const json &transaction)
    {
        std::string id = text(transaction, "id");
        const json details = transaction.value("details", json::object());
        const json payout = details.value("payout_totals", json(nullptr));
        const json totals = payout.is_object() ? payout : details.value("totals", json::object());
        bool topup = !database.query("SELECT 1 FROM balance_topups WHERE transaction_id = $1", {id}).empty();
        std::string kind = topup ? "balance" : text(transaction, "origin") == "subscription_charge" ? "overage" : !text(transaction, "subscription_id").empty() ? "plan" : "other";

        if (id.empty())
        {
            return;
        }

        database.query("INSERT INTO billing_transactions (id, environment, user_id, kind, currency, subtotal_cents, tax_cents, fee_cents, earnings_cents) "
                       "VALUES ($1, $2, (SELECT user_id FROM billing_customers WHERE customer_id = $3 LIMIT 1), $4, $5, $6, $7, $8, $9) ON CONFLICT (id) DO NOTHING",
                       {id, account().environment, text(transaction, "customer_id"), kind, text(totals, "currency_code"), std::to_string(amount_of(totals, "subtotal")),
                        std::to_string(amount_of(totals, "tax")), std::to_string(amount_of(totals, "fee")), std::to_string(amount_of(totals, "earnings"))});
    }

    // Top-ups paid by the event that runs, told once its transaction is committed
    thread_local std::vector<std::pair<std::string, int64_t>> paid_topups;

    // A top-up was paid: what was paid of its amount goes on the balance once, with what Paddle took of it
    // A discount in the checkout pays less than was asked, only what was paid counts
    // Answers whether the transaction was a top-up, a charge of use is not
    bool take_topup(Database &database, const json &transaction)
    {
        std::string id = text(transaction, "id");
        const json totals = transaction.value("details", json::object()).value("totals", json::object());
        int64_t paid_cents = text(totals, "currency_code") == "USD" ? amount_of(totals, "subtotal") - amount_of(totals, "discount") : 0;
        auto paid = database.query("UPDATE balance_topups SET status = 'paid', paid_at = now(), currency = $2, tax_cents = $3, fee_cents = $4, earnings_cents = $5, "
                                   "cents = LEAST(cents, $6) WHERE transaction_id = $1 AND status = 'pending' AND $6 > 0 RETURNING id, user_id, environment, cents",
                                   {id, text(totals, "currency_code"), std::to_string(amount_of(totals, "tax")), std::to_string(amount_of(totals, "fee")),
                                    std::to_string(amount_of(totals, "earnings")), std::to_string(paid_cents)});

        if (paid.empty())
        {
            bool topup = !database.query("SELECT 1 FROM balance_topups WHERE transaction_id = $1", {id}).empty();

            if (topup && paid_cents <= 0)
            {
                std::cerr << "top-up " << id << " was paid with nothing to add: " << text(totals, "currency_code") << " " << paid_cents << std::endl;
            }

            return topup;
        }

        database.query("INSERT INTO balance_entries (user_id, environment, kind, cents, topup_id, source) VALUES ($1, $2, 'topup', $3, $4, $5) ON CONFLICT (source) DO NOTHING",
                       {*paid.front()[1], *paid.front()[2], *paid.front()[3], *paid.front()[0], "topup:" + id});
        paid_topups.emplace_back(*paid.front()[1], std::stoll(*paid.front()[3]));

        return true;
    }

    // A refund or a chargeback of a top-up takes it back off the balance: one entry for each top-up, it follows the adjustments of it
    void refund_topup(Database &database, const std::string &transaction_id)
    {
        auto rows = database.query("UPDATE balance_topups SET refunded_cents = (SELECT COALESCE(sum(CASE WHEN action = 'chargeback_reverse' THEN -cents ELSE cents END), 0) "
                                   "FROM billing_adjustments WHERE transaction_id = $1 AND ((action = 'refund' AND status = 'approved') OR action IN ('chargeback', 'chargeback_reverse'))) "
                                   "WHERE transaction_id = $1 AND status = 'paid' RETURNING id, user_id, environment, refunded_cents",
                                   {transaction_id});

        if (rows.empty())
        {
            return;
        }

        database.query("INSERT INTO balance_entries (user_id, environment, kind, cents, topup_id, source) VALUES ($1, $2, 'refund', $3, $4, $5) "
                       "ON CONFLICT (source) DO UPDATE SET cents = EXCLUDED.cents",
                       {*rows.front()[1], *rows.front()[2], std::to_string(-std::stoll(*rows.front()[3])), *rows.front()[0], "refund:" + transaction_id});
    }

    // What Paddle tells of one transaction, its payment and what came back of it, is taken one after the other: two at the same moment wouldn't see each other
    void line_up_transaction(Database &database, const std::string &transaction_id)
    {
        ansekai::db::line_up(database, "paddle:" + transaction_id);
    }

    // A charge of use above the plan went through: its transaction is kept with the charge, a refund of it names that transaction
    // Paddle doesn't give the transaction when it takes the charge, it is the oldest charge of the subscription with that amount and no transaction yet
    void take_transaction(Database &database, const json &transaction)
    {
        line_up_transaction(database, text(transaction, "id"));
        keep_transaction(database, transaction);

        if (take_topup(database, transaction))
        {
            // Events come in any order: a refund that was here first is taken off now
            refund_topup(database, text(transaction, "id"));
            return;
        }

        if (text(transaction, "origin") != "subscription_charge" || text(transaction, "subscription_id").empty())
        {
            return;
        }

        const json details = transaction.value("details", json::object());
        int64_t subtotal = amount_of(details.value("totals", json::object()), "subtotal");

        // A charge whose answer never came is the one this transaction is, it is charged
        database.query("UPDATE overage_charges SET transaction_id = $1, status = 'charged', detail = '', updated_at = now() WHERE id = (SELECT id FROM overage_charges "
                       "WHERE subscription_id = $2 AND transaction_id = '' AND status IN ('charged', 'unsure') AND cents = $3 ORDER BY status = 'unsure', id LIMIT 1) "
                       "AND NOT EXISTS (SELECT 1 FROM overage_charges WHERE transaction_id = $1)",
                       {text(transaction, "id"), text(transaction, "subscription_id"), std::to_string(subtotal)});
        refund_of(database, text(transaction, "id"));
    }

    // A refund, credit or chargeback, kept as Paddle last sent it; one of a charge of use shows on that charge
    // A refund of a plan changes nothing here: the subscription goes on until it is canceled in Paddle, which tells the webhook
    void take_adjustment(Database &database, const json &adjustment)
    {
        std::string id = text(adjustment, "id");
        std::string transaction_id = text(adjustment, "transaction_id");
        std::string subscription_id = text(adjustment, "subscription_id");
        std::string updated = text(adjustment, "updated_at").empty() ? text(adjustment, "created_at") : text(adjustment, "updated_at");
        const json totals = adjustment.value("totals", json::object());

        if (id.empty() || transaction_id.empty() || updated.empty())
        {
            return;
        }

        line_up_transaction(database, transaction_id);

        auto owner = database.query("SELECT user_id FROM billing_subscriptions WHERE id = $1 UNION SELECT user_id FROM billing_customers WHERE customer_id = $2 LIMIT 1",
                                    {subscription_id, text(adjustment, "customer_id")});

        database.query("INSERT INTO billing_adjustments (id, environment, transaction_id, subscription_id, user_id, action, status, cents, currency, reason, updated_at) "
                       "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11::timestamptz) "
                       "ON CONFLICT (id) DO UPDATE SET status = EXCLUDED.status, cents = EXCLUDED.cents, reason = EXCLUDED.reason, updated_at = EXCLUDED.updated_at "
                       "WHERE billing_adjustments.updated_at <= EXCLUDED.updated_at",
                       {id, account().environment, transaction_id, subscription_id, owner.empty() ? ansekai::db::Value() : owner.front()[0], text(adjustment, "action"),
                        text(adjustment, "status"), std::to_string(amount_of(totals, "subtotal")), text(totals, "currency_code"), text(adjustment, "reason"), updated});
        refund_of(database, transaction_id);
        refund_topup(database, transaction_id);

        if (text(adjustment, "action") == "chargeback")
        {
            std::cerr << "a chargeback came for transaction " << transaction_id << " of subscription " << subscription_id << ": " << text(adjustment, "reason") << std::endl;
            ansekai::site::alerts::tell("A chargeback came", "Transaction " + transaction_id + " of subscription " + subscription_id + ": " + text(adjustment, "reason"));
        }
    }

    // Paddle tells what happened: signed with the secret of the destination, each event taken once and with its changes in one transaction,
    // so an event that fails here is sent again and nothing of it stays half done
    Response webhook(const Request &request)
    {
        if (!ansekai::billing::enabled())
        {
            return error_response(404, "not_found");
        }

        auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

        if (std::string why; !paddle::signed_by_paddle(request.header("Paddle-Signature"), request.body, account().webhook_secret, now, &why))
        {
            const Account &other = account().environment == "production" ? settings.sandbox : settings.production;

            // An event of the environment that doesn't run: taken as heard so Paddle doesn't keep failing it, it changes nothing here.
            // A subscription of that environment is asked of Paddle again once it runs, when its period passed without news
            if (configured(other) && paddle::signed_by_paddle(request.header("Paddle-Signature"), request.body, other.webhook_secret, now))
            {
                return {.body = json{{"ignored", other.environment}}.dump()};
            }

            std::cerr << "a webhook of Paddle was refused: " << why << std::endl;

            // A few can be anyone, many in a row with notifications that Paddle tries again mean the secret of the webhook is wrong
            if (++refused_webhooks >= 5 && paddle_is_waiting(now))
            {
                ansekai::site::alerts::raise("paddle webhook", "Paddle's notifications are refused", "The last one: " + why + ". Check the webhook secret of " +
                                                                                                          account().environment + " in the env file");
            }

            return error_response(401, "invalid_signature");
        }

        refused_webhooks = 0;
        ansekai::site::alerts::clear("paddle webhook");

        json event = ansekai::core::parse_json(request.body);
        std::string id = text(event, "event_id");
        std::string type = text(event, "event_type");
        std::string occurred = text(event, "occurred_at");

        if (id.empty() || type.empty() || occurred.empty() || !event.contains("data") || !event["data"].is_object())
        {
            return error_response(400, "invalid_event");
        }

        auto &database = ansekai::db::thread_connection();
        std::vector<std::pair<std::string, std::string>> changed;
        std::optional<std::string> owner;

        {
            Transaction transaction(database);
            bool fresh = !database.query("INSERT INTO billing_events (id, type, occurred_at) VALUES ($1, $2, $3::timestamptz) ON CONFLICT (id) DO NOTHING RETURNING id",
                                         {id, type, occurred})
                              .empty();

            if (fresh && type.starts_with("subscription."))
            {
                if ((owner = store_subscription(database, event["data"])))
                {
                    if (auto plan = settle_account(database, *owner))
                    {
                        changed.emplace_back(*owner, *plan);
                    }
                }
            }
            else if (fresh && type == "transaction.completed")
            {
                take_transaction(database, event["data"]);
            }
            else if (fresh && type.starts_with("adjustment."))
            {
                take_adjustment(database, event["data"]);
            }

            transaction.commit();
        }

        tell_left();

        // A subscription that starts, ends or falls behind changes what the account may spend above its plan
        if (owner)
        {
            refresh_rules(database, *owner);
        }

        // Only a first subscription keeps the trial of its price
        if (owner && type.starts_with("subscription."))
        {
            look_at_trial(database, event["data"]);
        }

        for (const auto &[user_id, cents] : paid_topups)
        {
            ansekai::site::notify::tell(database, user_id, ansekai::site::notify::kTopup, std::format("${:.2f} was added to your balance", static_cast<double>(cents) / 100.0),
                                        std::format("Your balance is ${:.2f} now.", static_cast<double>(balance_of(database, user_id)) / 100.0));
        }

        paid_topups.clear();

        // So does a top-up, a charge or a payment of the plan that is paid, given back or taken back through the bank
        if (type == "transaction.completed" || type.starts_with("adjustment."))
        {
            std::string transaction_id = text(event["data"], type == "transaction.completed" ? "id" : "transaction_id");

            for (const auto &row : database.query("SELECT user_id FROM balance_topups WHERE transaction_id = $1 "
                                                  "UNION SELECT user_id FROM overage_charges WHERE transaction_id = $1 "
                                                  "UNION SELECT user_id FROM billing_adjustments WHERE transaction_id = $1 AND user_id IS NOT NULL",
                                                  {transaction_id}))
            {
                refresh_rules(database, *row[0]);
            }
        }

        announce(database, changed);

        return {.body = "{}"};
    }

    // Has a subscription less than a day before its cancel, the last charge of it is made then
    bool on_last_day(Database &database, const std::string &subscription_id)
    {
        return !database.query("SELECT 1 FROM billing_subscriptions WHERE id = $1 AND cancel_at <= now() + interval '1 day'", {subscription_id}).empty();
    }

    // What payments run in now, empty while they are off
    std::string running_environment()
    {
        return ansekai::billing::enabled() ? account().environment : "";
    }

    // The payments that run once use is counted for them, empty before that and while they are off
    std::optional<counted::Span> counting(Database &database)
    {
        auto span = counted::running(database);

        return span && span->started && span->environment == running_environment() ? span : std::nullopt;
    }

    int64_t cents_of(double dollars)
    {
        return std::llround(dollars * 100.0);
    }

    std::string month_now(Database &database)
    {
        return *database.query("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')").front()[0];
    }

    // What use in regions above the free ones counts for: only Solo with a game that opens rooms everywhere has them
    double multiplier_of(Database &database, const std::string &user_id, std::string_view plan)
    {
        if (plan != "solo")
        {
            return 1;
        }

        auto rows = database.query("SELECT max(COALESCE(cardinality(room_regions), 0)) FROM games WHERE owner_id = $1 AND deleted_at IS NULL AND extra_regions", {user_id});

        return rows.front()[0] ? ansekai::usage::region_multiplier(std::stoi(*rows.front()[0])) : 1;
    }

    // Did a subscription of the account run at the end of this month, or does one run now when it is this one. Without it no card is behind the plan: Solo, a paid
    // plan the admin gave, or what comes after a subscription that ended
    bool subscribed_in(Database &database, const std::string &user_id, const std::string &month)
    {
        std::string until = ansekai::billing::money::month_range(month).second;

        return !database
                    .query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 AND environment = $2 AND COALESCE(started_at, updated_at) < $3::timestamptz AND "
                           "(status IN " ANSEKAI_RUNNING " OR updated_at >= $3::timestamptz) LIMIT 1",
                           {user_id, account().environment, until})
                    .empty();
    }

    // The rules of an account as every server applies them: the credit of its plan and the overage limits,
    // which allow nothing while the subscription can't be charged: one in its trial or one behind on its payment. Without one the balance pays
    json rules_for(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT plan, overage_limit_cents FROM users WHERE id = $1", {user_id});

        if (rows.empty())
        {
            return json::object();
        }

        auto plan = ansekai::auth::find_plan(*rows.front()[0]);

        auto span = plan && plan->id != ansekai::auth::kUnlimited ? counting(database) : std::nullopt;

        if (!span)
        {
            return json{{"enforced", false}};
        }

        // What was used while payments were off holds nothing back: the servers count the whole month, so it is on top of the credit. A server that didn't tell
        // yet what that was is left out of the month, with what is known to have a price there in its place
        std::string month = month_now(database);

        // A better plan that ended within the month counts until the end of it, like on the bill: its credit, its runs, and rooms elsewhere without the multiplier of Solo
        auto best = ansekai::auth::find_plan(ansekai::billing::plan_of_month(database, user_id, month, plan->id));
        const auto &counts = best && best->id != ansekai::auth::kUnlimited ? *best : *plan;
        double multiplier = multiplier_of(database, user_id, counts.id);
        auto rest = counted::rest(database, *span, user_id, month);
        // And what the servers don't count anymore comes off it: the bill has it, so the limits hold where the bill says. That is what it adds to what they count,
        // the runs of the plan are in there once
        int64_t gone = cents_of(ansekai::usage::price_of(database, user_id, month, rest.with_gone, counts.included_runs, multiplier)) -
                       cents_of(ansekai::usage::price_of(database, user_id, month, rest.seen, counts.included_runs, multiplier));
        int64_t free = cents_of(ansekai::usage::price_of(database, user_id, month, rest.free, 0, multiplier)) - gone;
        int64_t credit = counts.included_cents + free;
        json waiting = json::object();
        auto beside = rest.seen;

        for (const auto &[server, use] : rest.waiting)
        {
            // A server of an older build doesn't know that it is left out, for the minute until it told its part nobody is held back
            if (ansekai::usage::shared::from_before(server))
            {
                return json{{"enforced", false}};
            }

            // What it adds to the others, the runs of the plan are free once for all of them
            auto with_it = beside;

            with_it[server] = use;
            waiting[server] = use.any() ? cents_of(ansekai::usage::price_of(database, user_id, month, with_it, counts.included_runs, multiplier)) -
                                              cents_of(ansekai::usage::price_of(database, user_id, month, beside, counts.included_runs, multiplier))
                                        : 0;
            beside = std::move(with_it);
        }

        // Solo has no card: above its credit it spends the balance, what it took of it this month and what is left. The same with a paid plan that was given
        // A game that opens rooms everywhere makes the use outside its free regions count at the multiplier
        if (plan->id == "solo" || !running_subscription(database, user_id))
        {
            json extra = json::array();
            json games = json::object();
            auto stops = database.query("SELECT stop_regions_cents, stop_game_cents FROM users WHERE id = $1", {user_id}).front();
            int64_t balance = balance_of(database, user_id);

            // Down at the stop of the regions they open no new rooms, the ones that run end by themselves and still count at the multiplier
            for (const auto &row : database.query("SELECT id FROM games WHERE owner_id = $1 AND deleted_at IS NULL AND extra_regions", {user_id}))
            {
                // Only Solo pays for them, a paid plan has its regions
                if (plan->id == "solo" && balance > std::stoll(*stops[0]))
                {
                    extra.push_back(*row[0]);
                }
            }

            // What a card paid before counts too, when a subscription ended within the month
            int64_t taken = std::stoll(*database.query("SELECT COALESCE(sum((months ->> $3)::bigint), 0) FROM overage_charges WHERE user_id = $1 "
                                                       "AND (environment = $2 OR created_at < (SELECT min(created_at) FROM billing_spans))",
                                                       {user_id, account().environment, month})
                                            .front()[0]);
            // Down at the stop of the game nothing new starts, what runs ends with what is left; at zero that stops too
            int64_t allowed = taken + std::max<int64_t>(balance - std::stoll(*stops[1]), 0);
            int64_t hard = taken + std::max<int64_t>(balance, 0);

            for (const auto &row : database.query("SELECT id FROM games WHERE owner_id = $1 AND deleted_at IS NULL", {user_id}))
            {
                games[*row[0]] = allowed;
            }

            return json{{"enforced", true},
                        {"credit", credit},
                        {"free", free},
                        {"waiting", waiting},
                        {"runs", counts.included_runs},
                        {"account", allowed},
                        {"hard", hard},
                        {"games", games},
                        {"multiplier", multiplier},
                        {"extraRegions", extra}};
        }

        // Nothing above the plan either while a charge of it was refused, or on the last day of a subscription, after its last charge
        auto subscription = running_subscription(database, user_id);
        bool chargeable = subscription && subscription->status == "active" && !on_last_day(database, subscription->id) && unpaid_of(database, user_id).cents == 0;
        json games = json::object();

        for (const auto &row : database.query("SELECT id, overage_limit_cents FROM games WHERE owner_id = $1 AND deleted_at IS NULL", {user_id}))
        {
            games[*row[0]] = chargeable ? std::stoll(*row[1]) : 0;
        }

        return json{{"enforced", true}, {"credit", credit}, {"free", free}, {"waiting", waiting}, {"runs", counts.included_runs}, {"account", chargeable ? std::stoll(*rows.front()[1]) : 0}, {"games", games}};
    }

    void refresh_rules(Database &database, const std::string &user_id);

    // Accounts whose homes hear of new rules from the billing thread, a request that changed many doesn't wait for every server
    std::mutex told_mutex;
    std::set<std::string> homes_to_tell;

    // The billing thread looks every few seconds, a switch of payments doesn't wait for that
    std::mutex run_mutex;
    std::condition_variable_any run_wake;
    bool run_wanted = false;

    void wake_billing()
    {
        {
            std::scoped_lock lock(run_mutex);

            run_wanted = true;
        }

        run_wake.notify_one();
    }

    // Payments were turned on, off or moved: nothing is held back until use is counted for what runs now. One statement for everybody
    void let_everyone_go(Database &database)
    {
        auto rows = database.query("UPDATE users SET spend_rules = '{\"enforced\": false}', account_revision = account_revision + 1 WHERE spend_rules @> '{\"enforced\": true}' RETURNING id");
        std::scoped_lock lock(told_mutex);

        for (const auto &row : rows)
        {
            homes_to_tell.insert(*row[0]);
        }

        wake_billing();
    }

    void tell_homes(Database &database)
    {
        std::set<std::string> accounts;

        {
            std::scoped_lock lock(told_mutex);

            accounts.swap(homes_to_tell);
        }

        for (const std::string &user_id : accounts)
        {
            ansekai::network::homes::push_user(database, user_id);
        }
    }

    // The rules of every account with a game, once use is counted, a server told its part or a month began
    void refresh_everyone(Database &database)
    {
        for (const auto &row : database.query("SELECT DISTINCT owner_id FROM games WHERE deleted_at IS NULL"))
        {
            refresh_rules(database, *row[0]);
        }
    }

    // A limit that went down in the sandbox holds nothing up in production
    std::string floor_name(const std::string &month)
    {
        return account().environment == "production" ? month : month + " " + account().environment;
    }

    // What each open month used above the plan it had, of the use that has a price: at most the overage limit, and what was used under a higher one before stays
    std::map<std::string, int64_t> used_above(Database &database, const std::string &user_id)
    {
        std::map<std::string, int64_t> months;
        auto rows = database.query("SELECT plan, overage_limit_cents FROM users WHERE id = $1", {user_id});

        if (rows.empty())
        {
            return months;
        }

        std::string current = *rows.front()[0];
        int64_t account_limit = std::stoll(*rows.front()[1]);
        std::map<std::string, int64_t> floors;

        for (const auto &row : database.query("SELECT month, cents FROM overage_floors WHERE user_id = $1", {user_id}))
        {
            floors[*row[0]] = std::stoll(*row[1]);
        }

        for (const std::string &month : counted::open_months(database))
        {
            auto plan = ansekai::auth::find_plan(ansekai::billing::plan_of_month(database, user_id, month, current));

            if (!plan || plan->id == ansekai::auth::kUnlimited)
            {
                continue;
            }

            // Solo only ever pays from its balance, which its rules already keep it within, and so does a paid plan that was given. In the month that runs it is the
            // same as in the rules: without a subscription now the balance pays, whatever ended before
            bool by_balance = plan->id == "solo" || !subscribed_in(database, user_id, month);
            int64_t limit = by_balance ? std::numeric_limits<int32_t>::max() : std::max(account_limit, floors[floor_name(month)]);
            double used = ansekai::usage::price_of(database, user_id, month, counted::priced(database, user_id, month, account().environment), plan->included_runs,
                                                         multiplier_of(database, user_id, current == "solo" ? plan->id : std::string_view(current)));

            months[month] = ansekai::billing::money::owed_for_month(cents_of(used), plan->included_cents, limit, 0);
        }

        return months;
    }

    // The limit of an account goes down: what its months used above the plan until now stays owed, whenever the next charge comes. The caller holds
    // the row of the account
    void keep_used(Database &database, const std::string &user_id)
    {
        counted::measure_one(database, user_id);

        for (const auto &[month, cents] : used_above(database, user_id))
        {
            if (cents > 0)
            {
                database.query("INSERT INTO overage_floors (user_id, month, cents) VALUES ($1, $2, $3) ON CONFLICT (user_id, month) DO UPDATE SET cents = GREATEST(overage_floors.cents, EXCLUDED.cents)",
                               {user_id, floor_name(month), std::to_string(cents)});
            }
        }
    }

    // What an account owes for use above its plan, by month: the use above the credit, at most its overage limit, less what was charged already
    // The servers see a limit reached within seconds, the little use past it is charged only if the developer raises the limit later
    std::map<std::string, int64_t> owed(Database &database, const std::string &user_id)
    {
        auto months = used_above(database, user_id);

        // Charges from before use was kept by environment count wherever they were made
        for (const auto &row : database.query("SELECT m.key, sum(m.value::bigint) FROM overage_charges c, jsonb_each_text(c.months) m WHERE c.user_id = $1 "
                                              "AND (c.environment = $2 OR c.created_at < (SELECT min(created_at) FROM billing_spans)) GROUP BY m.key",
                                              {user_id, account().environment}))
        {
            if (auto month = months.find(*row[0]); month != months.end())
            {
                month->second -= std::stoll(*row[1]);
            }
        }

        std::erase_if(months, [](const auto &item) { return item.second <= 0; });

        return months;
    }

    // Use above the plan is paid from the balance first, the oldest months and the oldest top-ups first, and what is left goes on to the card
    // It is kept as a charge already made, so it is never owed again; the account is locked meanwhile so a balance is never spent twice
    // Gives what is still owed by month
    std::map<std::string, int64_t> pay_from_balance(Database &database, const std::string &user_id, const char *reason)
    {
        Transaction transaction(database);

        database.query("SELECT 1 FROM users WHERE id = $1 FOR NO KEY UPDATE", {user_id});
        counted::measure_one(database, user_id);

        auto months = owed(database, user_id);
        auto paid = ansekai::billing::money::pay_oldest_first(months, balance_of(database, user_id));
        int64_t used = 0;

        for (const auto &[month, take] : paid)
        {
            months[month] -= take;
            used += take;
        }

        if (used == 0)
        {
            return months;
        }

        std::erase_if(months, [](const auto &item) { return item.second == 0; });

        std::string charge = *database.query("INSERT INTO overage_charges (user_id, environment, months, cents, reason, status, detail) "
                                             "VALUES ($1, $2, $3::jsonb, $4, $5, 'charged', 'paid from the balance') RETURNING id",
                                             {user_id, account().environment, json(paid).dump(), std::to_string(used), reason})
                                  .front()[0];

        // Never taken for a transaction of Paddle, those match a charge without one
        database.query("UPDATE overage_charges SET transaction_id = $2 WHERE id = $1", {charge, "balance:" + charge});

        int64_t rest = used;

        for (const auto &row : database.query("SELECT t.id, t.cents - t.refunded_cents + COALESCE((SELECT sum(e.cents) FROM balance_entries e WHERE e.topup_id = t.id AND e.kind = 'use'), 0) "
                                              "FROM balance_topups t WHERE t.user_id = $1 AND t.environment = $2 AND t.status = 'paid' ORDER BY t.paid_at, t.id",
                                              {user_id, account().environment}))
        {
            int64_t take = std::min(rest, std::max<int64_t>(std::stoll(*row[1]), 0));

            if (take > 0)
            {
                database.query("INSERT INTO balance_entries (user_id, environment, kind, cents, topup_id, source) VALUES ($1, $2, 'use', $3, $4, $5)",
                               {user_id, account().environment, std::to_string(-take), *row[0], "use:" + charge + ":" + *row[0]});
                rest -= take;
            }

            if (rest == 0)
            {
                break;
            }
        }

        // A balance that came from no top-up left: a gift of the admin, or a chargeback won back
        if (rest > 0)
        {
            database.query("INSERT INTO balance_entries (user_id, environment, kind, cents, source) VALUES ($1, $2, 'use', $3, $4)",
                           {user_id, account().environment, std::to_string(-rest), "use:" + charge});
        }

        transaction.commit();

        return months;
    }

    // A month of Solo or of a plan that was given is only ever paid from the balance, a card that came with a later plan never pays it
    void leave_to_balance(Database &database, const std::string &user_id, std::map<std::string, int64_t> &months)
    {
        auto rows = database.query("SELECT plan FROM users WHERE id = $1", {user_id});

        std::erase_if(months,
                      [&](const auto &item)
                      { return rows.empty() || ansekai::billing::plan_of_month(database, user_id, item.first, *rows.front()[0]) == "solo" || !subscribed_in(database, user_id, item.first); });
    }

    // Charge what an account owes in one go, the balance pays first; what is left waits for the next week while it is under a dollar
    // Gives the charge that was made for it, empty when there was nothing to charge
    // The account stays locked until the charge is written: a second call at the same time, like two cancels or a cancel and the week,
    // waits and then finds the months charged already, nothing is owed twice
    std::optional<int64_t> add_charge(Database &database, const std::string &user_id, const char *reason)
    {
        Transaction transaction(database);

        database.query("SELECT 1 FROM users WHERE id = $1 FOR NO KEY UPDATE", {user_id});

        auto months = pay_from_balance(database, user_id, reason);
        int64_t cents = 0;

        leave_to_balance(database, user_id, months);

        for (const auto &[month, part] : months)
        {
            cents += part;
        }

        if (cents < kMinimumCents)
        {
            transaction.commit();
            return std::nullopt;
        }

        auto made = database.query("INSERT INTO overage_charges (user_id, environment, months, cents, reason) VALUES ($1, $2, $3::jsonb, $4, $5) RETURNING id",
                                   {user_id, account().environment, json(months).dump(), std::to_string(cents), reason});

        transaction.commit();

        return std::stoll(*made.front()[0]);
    }

    // Send a charge to Paddle on the subscription of its account, each month of it a line of the invoice
    bool send_charge(Database &database, int64_t charge_id)
    {
        auto rows = database.query("SELECT user_id, months::text FROM overage_charges WHERE id = $1", {std::to_string(charge_id)});

        if (rows.empty())
        {
            return false;
        }

        const std::string &user_id = *rows.front()[0];
        auto subscription = running_subscription(database, user_id);
        auto mark = [&](const char *status, const std::string &detail, const std::string &subscription_id, bool tried)
        {
            database.query("UPDATE overage_charges SET status = $2, detail = $3, subscription_id = $4, attempts = attempts + $5, updated_at = now() WHERE id = $1",
                           {std::to_string(charge_id), status, detail, subscription_id, tried ? "1" : "0"});
        };

        if (!subscription)
        {
            mark("uncollectible", "no subscription runs", "", false);
            return false;
        }

        // Paddle takes no charge on a subscription behind on its payment, it waits for the card to work again
        if (subscription->status == "past_due")
        {
            return false;
        }

        if (account().usage_product.empty())
        {
            // A setting of the admin is missing, no card refused anything: it waits an hour and counts as no refusal
            database.query("UPDATE overage_charges SET status = 'failed', attempts = GREATEST(attempts, 1), detail = 'the usage product of Paddle is not set', updated_at = now() WHERE id = $1",
                           {std::to_string(charge_id)});
            return false;
        }

        json items = json::array();

        const json months = json::parse(*rows.front()[1]);

        for (const auto &[month, cents] : months.items())
        {
            int month_number = std::stoi(month.substr(5, 2));
            std::string description = "Use above the " + ansekai::auth::plan_label(subscription->plan) + " plan in " + std::string(kMonthNames[month_number - 1]) + " " + month.substr(0, 4);

            items.push_back({{"quantity", 1},
                             {"price", {{"description", description},
                                        {"name", "Usage"},
                                        {"product_id", account().usage_product},
                                        {"tax_mode", "account_setting"},
                                        {"unit_price", {{"amount", std::to_string(cents.get<int64_t>())}, {"currency_code", "USD"}}}}}});
        }

        // One sender takes it, the loop and a cancel may find it at the same time. Without an answer, or when this server dies meanwhile, it stays
        // unsure and Paddle is asked whether it happened
        if (database.query("UPDATE overage_charges SET status = 'unsure', subscription_id = $2, sent_at = now(), updated_at = now() WHERE id = $1 AND status IN ('waiting', 'failed') RETURNING id",
                           {std::to_string(charge_id), subscription->id})
                .empty())
        {
            return false;
        }

        auto answer = paddle::call("POST", "/subscriptions/" + subscription->id + "/charge", {{"effective_from", "immediately"}, {"items", items}});
        auto outcome = ansekai::billing::money::charge_outcome(answer.status);
        bool done = outcome == ansekai::billing::money::Outcome::Charged;

        // No answer may still be a charge: Paddle has no idempotency keys, so it isn't sent again before its transactions show it didn't happen
        if (outcome == ansekai::billing::money::Outcome::Unknown)
        {
            mark("unsure", paddle::problem(answer), subscription->id, true);
            return false;
        }

        mark(done ? "charged" : "failed", done ? "" : paddle::problem(answer), subscription->id, true);

        // A charge that is refused again stops the use above the plan, one that is paid at last lets it go on
        refresh_rules(database, user_id);

        // The last try failed: nobody charges it anymore unless the admin looks
        if (!done)
        {
            auto tried = database.query("SELECT c.attempts, c.cents, COALESCE(u.email, '') FROM overage_charges c JOIN users u ON u.id = c.user_id WHERE c.id = $1",
                                        {std::to_string(charge_id)});

            if (!tried.empty() && std::stoi(*tried.front()[0]) >= kMaxChargeAttempts)
            {
                ansekai::site::alerts::tell("A charge of use above a plan failed for good",
                                            std::format("{} cents of {}, charge {}: {}", *tried.front()[1], *tried.front()[2], charge_id, paddle::problem(answer)));
            }
        }

        return done;
    }

    // Solo and a paid plan that was given pay the use above their credit from the balance as it goes, a part it couldn't pay waits for a top-up
    // Its rules follow: a new month starts its credit again and a top-up or a refund changes what it may spend
    void charge_solo(Database &database)
    {
        for (const auto &row : database.query("SELECT u.id FROM users u WHERE (EXISTS (SELECT 1 FROM balance_entries e WHERE e.user_id = u.id AND e.environment = $1) AND (u.plan = 'solo' OR "
                                              "NOT EXISTS (SELECT 1 FROM billing_subscriptions s WHERE s.user_id = u.id AND s.environment = $1 AND s.status IN " ANSEKAI_RUNNING "))) "
                                              "OR (u.plan = 'solo' AND EXISTS (SELECT 1 FROM games g WHERE g.owner_id = u.id AND g.extra_regions))",
                                              {account().environment}))
        {
            pay_from_balance(database, *row[0], "hour");
            refresh_rules(database, *row[0]);
        }
    }

    std::string dollars(int64_t cents)
    {
        return std::format("${:.2f}", static_cast<double>(cents) / 100.0);
    }

    // What the month before cost, the curve of an account that drew none goes a quarter above it
    int64_t last_month_cents(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT u.plan, to_char(date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month', 'YYYY-MM') FROM users u WHERE u.id = $1", {user_id});

        if (rows.empty())
        {
            return 0;
        }

        auto plan = ansekai::auth::find_plan(*rows.front()[0]);

        // Only what has a price while payments run, a month without them says nothing about what the next one costs
        return cents_of(ansekai::usage::price_of(database, user_id, *rows.front()[1], counted::priced(database, user_id, *rows.front()[1], account().environment), plan ? plan->included_runs : 0,
                                                 multiplier_of(database, user_id, *rows.front()[0])));
    }

    // The points of a curve over the month: its start, its quarters and its end; none drawn goes straight to the month before and a quarter, $10 at least
    std::vector<int64_t> curve_of(Database &database, const std::string &user_id, const json &drawn)
    {
        std::vector<int64_t> points;

        for (const auto &point : drawn.is_array() ? drawn : json::array())
        {
            points.push_back(point.get<int64_t>());
        }

        if (points.size() == 5)
        {
            return points;
        }

        int64_t end = std::max<int64_t>(last_month_cents(database, user_id) * 5 / 4, 1000);

        return {0, end / 4, end / 2, end * 3 / 4, end};
    }

    // Where the curve is now, between the two points around this moment of the month
    double spend_curve_at(Database &database, const std::string &user_id, const json &drawn)
    {
        auto points = curve_of(database, user_id, drawn);
        double share = std::stod(*database.query("SELECT EXTRACT(EPOCH FROM now() - date_trunc('month', now() AT TIME ZONE 'UTC')) / "
                                                 "EXTRACT(EPOCH FROM interval '1 month' + date_trunc('month', now() AT TIME ZONE 'UTC') - date_trunc('month', now() AT TIME ZONE 'UTC'))")
                                      .front()[0]);
        double at = std::clamp(share, 0.0, 1.0) * 4;
        auto low = std::min<std::size_t>(static_cast<std::size_t>(at), 3);

        return static_cast<double>(points[low]) + (static_cast<double>(points[low + 1] - points[low]) * (at - static_cast<double>(low)));
    }

    // Tell what a developer asked to hear of: a balance that runs low, the stops of Solo reached, use that runs faster than it used to
    // Each is told once and again only after it cleared
    void check_notices(Database &database)
    {
        namespace notify = ansekai::site::notify;

        for (const auto &row : database.query("SELECT u.id, u.plan, u.stop_regions_cents, u.stop_game_cents, "
                                              "EXISTS (SELECT 1 FROM games g WHERE g.owner_id = u.id AND g.extra_regions AND g.deleted_at IS NULL), "
                                              "COALESCE((SELECT bool_or(e.kind = 'gift') AND NOT bool_or(e.cents < 0) FROM balance_entries e WHERE e.user_id = u.id AND e.environment = $1), false) FROM users u "
                                              "WHERE EXISTS (SELECT 1 FROM balance_entries e WHERE e.user_id = u.id AND e.environment = $1) "
                                              "OR EXISTS (SELECT 1 FROM billing_subscriptions s WHERE s.user_id = u.id AND s.environment = $1 AND s.status IN ('active', 'past_due'))",
                                              {account().environment}))
        {
            const std::string &user_id = *row[0];
            bool solo = *row[1] == "solo";
            int64_t balance = balance_of(database, user_id);
            json settings = notify::settings_of(database, user_id);
            int64_t low = settings[notify::kBalanceLow]["cents"].get<int64_t>();
            int64_t stop_regions = std::stoll(*row[2]);
            int64_t stop_game = std::stoll(*row[3]);

            // A small gift that nothing was taken from yet didn't run low, who got it heard of it a moment ago
            if (balance <= low && *row[5] != "t")
            {
                notify::tell(database, user_id, notify::kBalanceLow, "Your balance is down to " + dollars(balance),
                             solo                                            ? "More regions stop at " + dollars(stop_regions) + " and the game at " + dollars(stop_game) + ". Add balance to go on."
                             : running_subscription(database, user_id)       ? "Use above your plan goes to your card once it is gone."
                                                                             : "Use above your plan stops at " + dollars(stop_game) + ". Add balance to go on.",
                             true);
            }
            else
            {
                notify::clear(database, user_id, notify::kBalanceLow);
            }

            if (solo && *row[4] == "t" && balance <= stop_regions)
            {
                notify::tell(database, user_id, notify::kRegionsStopped, "More regions stopped",
                             "Your balance reached " + dollars(stop_regions) + ", so new rooms open only in the first region and the home of the game. Rooms that run end by themselves.", true);
            }
            else if (balance > stop_regions)
            {
                notify::clear(database, user_id, notify::kRegionsStopped);
            }

            auto standing = ansekai::usage::standing_of(database, user_id);
            int64_t used = used_this_month(standing);

            // Told when the servers really hold the game back, not for a balance that was never needed
            if (solo && standing.reached)
            {
                notify::tell(database, user_id, notify::kGameStopped, "Your game stopped",
                             "Your balance reached " + dollars(stop_game) + ", so nothing new starts above the credit of Solo. Rooms that run end with what is left. Add balance to go on.", true);
            }
            else if (!standing.reached)
            {
                notify::clear(database, user_id, notify::kGameStopped);
            }

            // Once an hour what the month used so far, the last hour against the hours of the week before it
            std::string month = *database.query("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')").front()[0];

            database.query("INSERT INTO spend_samples (user_id, month, used_cents) SELECT $1, $2, $3 "
                           "WHERE NOT EXISTS (SELECT 1 FROM spend_samples WHERE user_id = $1 AND at > now() - interval '1 hour')",
                           {user_id, month, std::to_string(used)});
            database.query("DELETE FROM spend_samples WHERE user_id = $1 AND at < now() - interval '40 days'", {user_id});

            // The month so far against the curve the developer drew, or the month before going a quarter further
            double limit = spend_curve_at(database, user_id, settings[notify::kSpendFast]["curve"]);

            if (used >= 100 && static_cast<double>(used) > limit)
            {
                notify::tell(database, user_id, notify::kSpendFast, "Your games spend faster than your curve",
                             "The month cost " + dollars(used) + " so far, your curve allows " + dollars(std::llround(limit)) + " by now.", true);
            }
            else
            {
                notify::clear(database, user_id, notify::kSpendFast);
            }
        }
    }

    // Use above the plan is charged every week from when the main first saw the subscription, and once more on the last day before a cancel;
    // a week under a dollar waits for the next one. A charge Paddle refused is tried again, an hour later each time
    // A charge Paddle didn't answer: its transactions of the subscription tell whether it happened, the webhook may have told it already.
    // One that is there is charged, one that isn't goes again like a failed one; while Paddle can't be asked it waits. Either way the account may stand
    // somewhere else after it
    void settle_unsure(Database &database)
    {
        std::set<std::string> settled;

        for (const auto &row : database.query("SELECT id, subscription_id, cents, to_char((sent_at - interval '1 minute') AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS'), user_id "
                                              "FROM overage_charges WHERE environment = $1 AND status = 'unsure' AND updated_at <= now() - interval '10 minutes'",
                                              {account().environment}))
        {
            auto listed = paddle::call("GET", "/transactions?subscription_id=" + *row[1] + "&per_page=50");

            if (listed.status != 200 || !listed.body.is_array())
            {
                continue;
            }

            std::string found;

            for (const auto &transaction : listed.body)
            {
                const json details = transaction.value("details", json::object());
                std::string id = text(transaction, "id");

                if (text(transaction, "origin") == "subscription_charge" && text(transaction, "created_at").substr(0, 19) >= *row[3] &&
                    amount_of(details.value("totals", json::object()), "subtotal") == std::stoll(*row[2]) &&
                    database.query("SELECT 1 FROM overage_charges WHERE transaction_id = $1", {id}).empty())
                {
                    found = id;
                    break;
                }
            }

            if (!found.empty())
            {
                Transaction transaction(database);

                // A refund of it may be here already
                line_up_transaction(database, found);
                database.query("UPDATE overage_charges SET status = 'charged', transaction_id = $2, detail = '', updated_at = now() WHERE id = $1 AND status = 'unsure'",
                               {*row[0], found});
                refund_of(database, found);
                transaction.commit();
            }
            else
            {
                database.query("UPDATE overage_charges SET status = 'failed', detail = 'Paddle never answered and has no transaction of it, it goes again', "
                               "updated_at = now() - interval '1 hour' * attempts WHERE id = $1 AND status = 'unsure'",
                               {*row[0]});
            }

            settled.insert(*row[4]);
        }

        for (const std::string &user_id : settled)
        {
            refresh_rules(database, user_id);
        }
    }

    void charge_usage(Database &database)
    {
        // Every charge would wait its 20 seconds, the next round goes on where this one stopped. So does one after payments were turned off meanwhile
        auto stop = [] { return paddle::silent() || !ansekai::billing::enabled(); };

        for (const auto &row : database.query("SELECT s.user_id, w.next_at IS NULL, "
                                              "COALESCE(s.cancel_at <= now() + interval '1 day' AND w.next_at <= s.cancel_at, false) "
                                              "FROM billing_subscriptions s LEFT JOIN overage_weeks w ON w.user_id = s.user_id "
                                              "WHERE s.environment = $1 AND s.status IN ('active', 'past_due') "
                                              "AND (w.next_at IS NULL OR w.next_at <= now() OR (s.cancel_at <= now() + interval '1 day' AND w.next_at <= s.cancel_at))",
                                              {account().environment}))
        {
            if (stop())
            {
                return;
            }

            const std::string &user_id = *row[0];
            bool first = *row[1] == "t";
            bool last = *row[2] == "t";

            // From the last charge on nothing above the plan is used, nobody could charge it anymore
            if (last)
            {
                refresh_rules(database, user_id);
            }

            if (!first)
            {
                if (auto charge = add_charge(database, user_id, last ? "end" : "week"))
                {
                    send_charge(database, *charge);
                }
            }

            // After the last look before a cancel the next one is past it, the subscription ends before then
            database.query("INSERT INTO overage_weeks (user_id, next_at) VALUES ($1, now() + $2 * interval '1 second') "
                           "ON CONFLICT (user_id) DO UPDATE SET next_at = EXCLUDED.next_at",
                           {user_id, std::to_string(settings.week.count())});

            if (last)
            {
                database.query("UPDATE overage_weeks w SET next_at = GREATEST(w.next_at, s.cancel_at + interval '1 second') FROM billing_subscriptions s "
                               "WHERE w.user_id = $1 AND s.user_id = w.user_id AND s.cancel_at IS NOT NULL",
                               {user_id});
            }
        }

        if (stop())
        {
            return;
        }

        settle_unsure(database);

        for (const auto &row : database.query("SELECT id FROM overage_charges WHERE environment = $1 AND status IN ('waiting', 'failed') AND attempts < $2 "
                                              "AND updated_at <= now() - interval '1 hour' * attempts",
                                              {account().environment, std::to_string(kMaxChargeAttempts)}))
        {
            if (stop())
            {
                return;
            }

            send_charge(database, std::stoll(*row[0]));
        }
    }

    // A subscription whose period ended a day ago without word from Paddle, or whose cancel passed: this server asks Paddle itself
    // A lost webhook can't leave an account on a plan nobody pays for, or a renewal unseen
    void check_overdue(Database &database)
    {
        for (const auto &row : database.query("SELECT id FROM billing_subscriptions WHERE environment = $1 AND status IN " ANSEKAI_RUNNING " "
                                              "AND (period_ends_at < now() - interval '1 day' OR cancel_at < now() - interval '1 hour') "
                                              "AND (checked_at IS NULL OR checked_at < now() - interval '6 hours') LIMIT 100",
                                              {account().environment}))
        {
            auto answer = paddle::call("GET", "/subscriptions/" + *row[0]);

            database.query("UPDATE billing_subscriptions SET checked_at = now() WHERE id = $1", {*row[0]});

            if (answer.status == 200 && answer.body.is_object())
            {
                std::cerr << "subscription " << *row[0] << " was past its period without news, Paddle says it is " << text(answer.body, "status") << std::endl;
                take_answer(database, answer.body);
            }
        }
    }

    // Second trials that couldn't be ended when they came, Paddle or this server may have been away
    void end_second_trials(Database &database)
    {
        for (const auto &row : database.query("SELECT s.id FROM billing_subscriptions s WHERE s.environment = $1 AND s.status = 'trialing' AND s.cancel_at IS NULL AND "
                                              "EXISTS (" ANSEKAI_BEGAN_BEFORE ") LIMIT 100",
                                              {account().environment}))
        {
            auto answer = paddle::call("GET", "/subscriptions/" + *row[0]);

            if (answer.status == 200 && answer.body.is_object())
            {
                take_answer(database, answer.body);
            }
        }
    }

    // Notifications Paddle gave up on: each is sent again a few times, one whose event this server already took is left
    void replay_failed(Database &database)
    {
        constexpr int kMaxReplays = 5;
        auto listed = paddle::call("GET", "/notifications?status=failed&per_page=200");

        if (listed.status != 200 || !listed.body.is_array())
        {
            return;
        }

        for (const auto &notification : listed.body)
        {
            std::string id = text(notification, "id");
            const json payload = notification.value("payload", json::object());
            std::string event = text(payload, "event_id");

            // Only an event can be replayed, a replay of a replay can't; events of other things than subscriptions change nothing here
            std::string type = text(notification, "type");
            bool wanted = type.starts_with("subscription.") || type == "transaction.completed" || type.starts_with("adjustment.");

            if (id.empty() || text(notification, "origin") != "event" || !wanted)
            {
                continue;
            }

            if (!event.empty() && !database.query("SELECT 1 FROM billing_events WHERE id = $1", {event}).empty())
            {
                continue;
            }

            auto tried = database.query("SELECT attempts FROM billing_replays WHERE notification_id = $1", {id});

            if (!tried.empty() && std::stoi(*tried.front()[0]) >= kMaxReplays)
            {
                continue;
            }

            auto replayed = paddle::call("POST", "/notifications/" + id + "/replay");

            database.query("INSERT INTO billing_replays (notification_id, event_id, attempts) VALUES ($1, $2, 1) "
                           "ON CONFLICT (notification_id) DO UPDATE SET attempts = billing_replays.attempts + 1, replayed_at = now()",
                           {id, event});

            if (replayed.status / 100 != 2)
            {
                std::cerr << "notification " << id << " couldn't be sent again: " << paddle::problem(replayed) << std::endl;
            }
            else if (!tried.empty() && std::stoi(*tried.front()[0]) + 1 >= kMaxReplays)
            {
                std::cerr << "notification " << id << " of " << text(notification, "type") << " was sent again " << kMaxReplays
                          << " times and still didn't arrive, check the webhook of Paddle" << std::endl;
                ansekai::site::alerts::tell("A notification of Paddle never arrived", text(notification, "type") + " " + id + " was sent again " +
                                                                                           std::to_string(kMaxReplays) + " times, check the webhook in Paddle and the logs");
            }
        }
    }

    // Gifts that ran out: the account goes to what it pays for, with no payments on that is the free plan
    void end_gifts(Database &database)
    {
        std::vector<std::pair<std::string, std::string>> changed;

        for (const auto &row : database.query("SELECT DISTINCT user_id FROM plan_gifts WHERE NOT ended AND ends_at <= now()"))
        {
            Transaction transaction(database);

            database.query("UPDATE plan_gifts SET ended = true WHERE user_id = $1 AND NOT ended AND ends_at <= now()", {*row[0]});

            if (auto plan = settle_account(database, *row[0]))
            {
                changed.emplace_back(*row[0], *plan);
            }

            transaction.commit();
        }

        // The rules first, the homes hear both together
        for (const auto &[user_id, plan] : changed)
        {
            ansekai::billing::refresh_limits(database, user_id);
        }

        announce(database, changed);
    }

    void run_once(Database &database, std::chrono::steady_clock::time_point &next_usage, std::chrono::steady_clock::time_point &next_check)
    {
        std::vector<std::pair<std::string, std::string>> changed;

        // A dearer plan paid until a time that passed: the account goes to the plan of its price
        for (const auto &row : database.query("SELECT DISTINCT user_id FROM billing_subscriptions WHERE paid_until <= now()"))
        {
            Transaction transaction(database);

            database.query("UPDATE billing_subscriptions SET paid_plan = NULL, paid_until = NULL WHERE user_id = $1 AND paid_until <= now()", {*row[0]});

            if (auto plan = settle_account(database, *row[0]))
            {
                changed.emplace_back(*row[0], *plan);
            }

            transaction.commit();
        }

        announce(database, changed);

        std::map<std::string, json> trials;

        {
            std::scoped_lock lock(trials_mutex);

            trials.swap(trials_seen);
        }

        for (const auto &[id, subscription] : trials)
        {
            end_second_trial(database, subscription);
        }

        if (std::chrono::steady_clock::now() >= next_usage)
        {
            next_usage = std::chrono::steady_clock::now() + settings.usage_every;
            charge_usage(database);
            charge_solo(database);
            check_notices(database);
        }

        if (std::chrono::steady_clock::now() >= next_check)
        {
            next_check = std::chrono::steady_clock::now() + settings.check_every;
            check_overdue(database);
            end_second_trials(database);
            replay_failed(database);
        }
    }
} // namespace

namespace
{
    // The environment of payments on the admin side: which one runs and which ones are set in the env file
    // What came in: since the start and this month, by what it was for, less refunds; what the month still expects;
    // and the balance: what was added, spent, given back and what is still held, money that isn't ours to take out yet
    Response admin_revenue(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        const std::string environment = account().environment;

        // Refunds and chargebacks of a transaction, less chargebacks won back
        const std::string refunded = "COALESCE((SELECT sum(CASE WHEN a.action = 'chargeback_reverse' THEN -a.cents ELSE a.cents END) FROM billing_adjustments a "
                                     "WHERE a.transaction_id = t.id AND ((a.action = 'refund' AND a.status = 'approved') OR a.action IN ('chargeback', 'chargeback_reverse'))), 0)";

        auto sums = [&](const std::string &when) {
            json kinds = json::object();

            for (const auto &row : database.query("SELECT t.kind, t.currency, count(*), sum(t.subtotal_cents), sum(t.fee_cents), sum(t.earnings_cents), sum(" + refunded + ") "
                                                  "FROM billing_transactions t WHERE t.environment = $1 " + when + " GROUP BY t.kind, t.currency ORDER BY t.kind, t.currency",
                                                  {environment}))
            {
                kinds[*row[0]].push_back({{"currency", *row[1]},
                                          {"payments", std::stoll(*row[2])},
                                          {"grossCents", std::stoll(*row[3])},
                                          {"feeCents", std::stoll(*row[4])},
                                          {"earningsCents", std::stoll(*row[5])},
                                          {"refundedCents", std::stoll(*row[6])}});
            }

            return kinds;
        };

        // Subscriptions that renew before the month ends at the price Paddle sells them for now, and the use above plans not charged yet
        int64_t renewals = 0;
        json offers = current_offers();

        for (const auto &row : database.query("SELECT plan, billing_interval FROM billing_subscriptions WHERE environment = $1 AND status = 'active' "
                                              "AND period_ends_at < date_trunc('month', now()) + interval '1 month' AND (cancel_at IS NULL OR cancel_at > period_ends_at)",
                                              {environment}))
        {
            if (offers.is_object() && offers.contains(*row[0]) && offers[*row[0]].contains(*row[1]))
            {
                renewals += offers[*row[0]][*row[1]].value("cents", int64_t(0));
            }
        }

        int64_t usage = 0;

        for (const auto &row : database.query("SELECT DISTINCT user_id FROM billing_subscriptions WHERE environment = $1 AND status IN ('active', 'past_due')", {environment}))
        {
            auto months = owed(database, *row[0]);

            leave_to_balance(database, *row[0], months);

            for (const auto &[month, cents] : months)
            {
                usage += cents;
            }
        }

        // Only what was paid counts here. A gift is no money that came in, so what is left of one isn't held for anybody, and what was used of one wasn't
        // spent: use takes the top-ups first, what no top-up stands behind comes after them
        auto balance = database.query("SELECT COALESCE(sum(added), 0), COALESCE(sum(back), 0), COALESCE(sum(held), 0), count(*) FILTER (WHERE added > 0), COALESCE(sum(gifts), 0) FROM ("
                                      "SELECT COALESCE(sum(cents) FILTER (WHERE kind = 'topup'), 0) AS added, COALESCE(-sum(cents) FILTER (WHERE kind = 'refund'), 0) AS back, "
                                      "LEAST(sum(cents), GREATEST(COALESCE(sum(cents) FILTER (WHERE topup_id IS NOT NULL), 0), 0)) AS held, "
                                      "COALESCE(sum(cents) FILTER (WHERE kind = 'gift'), 0) AS gifts FROM balance_entries WHERE environment = $1 GROUP BY user_id) b",
                                      {environment})
                           .front();
        int64_t added = std::stoll(*balance[0]);
        int64_t back = std::stoll(*balance[1]);
        int64_t held = std::stoll(*balance[2]);
        auto first = database.query("SELECT to_char(min(completed_at) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM billing_transactions WHERE environment = $1", {environment});

        return {.body = json{{"environment", environment},
                             {"since", first.front()[0] ? json(*first.front()[0]) : json(nullptr)},
                             {"total", sums("")},
                             {"month", sums("AND t.completed_at >= date_trunc('month', now())")},
                             {"expected", {{"renewalsCents", renewals}, {"usageCents", usage}}},
                             {"balance", {{"addedCents", added},
                                          {"spentCents", added - back - held},
                                          {"refundedCents", back},
                                          {"heldCents", held},
                                          {"accounts", std::stoll(*balance[3])},
                                          {"giftCents", std::stoll(*balance[4])}}}}
                            .dump()};
    }

    // Each paid plan that is sold: whether its trial is on, and the trial its prices have in Paddle, null when they have none
    json trials_json()
    {
        json trials = json::object();
        json offers = current_offers();

        for (const auto &price : prices())
        {
            json trial = offers.is_object() ? offers.value(price.plan, json::object()).value(price.interval, json::object()).value("trial", json(nullptr)) : json(nullptr);

            if (!trials.contains(price.plan) || (trials[price.plan]["trial"].is_null() && !trial.is_null()))
            {
                trials[price.plan] = {{"on", trial_on(price.plan)}, {"trial", trial}};
            }
        }

        return trials;
    }

    Response admin_payments(const Request &request)
    {
        auto admin = ansekai::site::admin_of(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        return {.body = json{{"environment", paddle::environment()},
                             {"enabled", ansekai::site::settings()->payments_enabled},
                             {"note", ansekai::site::settings()->payments_note},
                             {"requests", ansekai::site::settings()->plan_requests},
                             {"trials", trials_json()},
                             {"sandbox", configured(settings.sandbox)},
                             {"production", configured(settings.production)},
                             {"adminEmail", !admin->email.empty()}}
                            .dump()};
    }

    // Turning payments off and on: off, the environment that runs sells nothing and Paddle isn't heard, the plans people have stay.
    // Told to the admin email like a switch of the environment
    Response turn_payments(const Request &request, const ansekai::auth::User &admin, const json &wanted)
    {
        if (!wanted.is_boolean())
        {
            return error_response(400, "invalid_enabled");
        }

        if (admin.email.empty())
        {
            return error_response(409, "admin_email_required");
        }

        bool enabled = wanted.get<bool>();

        if (enabled && !configured(account()))
        {
            return error_response(409, "payments_not_configured");
        }

        if (ansekai::site::settings()->payments_enabled == enabled)
        {
            return admin_payments(request);
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET payments_enabled = $1", {enabled ? "true" : "false"});
        ansekai::site::load(database);
        counted::follow(database, running_environment());
        let_everyone_go(database);

        auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());

        ansekai::mail::send_to_user(database, admin.id, ansekai::mail::templates::kPaymentsChanged,
                                    {{"enabled", enabled ? "on" : "off"}, {"time", std::format("{:%Y-%m-%d %H:%M}", now)}, {"address", request.peer}});
        std::cerr << "payments turned " << (enabled ? "on" : "off") << " by the admin from " << request.peer << std::endl;

        return admin_payments(request);
    }

    // The text the checkout shows while payments are off: it sells nothing, so no admin email is needed for it
    Response set_payments_note(const Request &request, const json &wanted)
    {
        if (!wanted.is_string() || wanted.get<std::string>().size() > kPaymentsNoteMax)
        {
            return error_response(400, "invalid_note");
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET payments_note = $1", {wanted.get<std::string>()});
        ansekai::site::load(database);

        return admin_payments(request);
    }

    // Opening and closing the form that asks the admin for a plan, it works with payments on or off
    Response open_plan_requests(const Request &request, const json &wanted)
    {
        if (!wanted.is_boolean())
        {
            return error_response(400, "invalid_requests");
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET plan_requests = $1", {wanted.get<bool>() ? "true" : "false"});
        ansekai::site::load(database);

        return admin_payments(request);
    }

    // The admin turns the trial of plans on or off, like {"studio": false}; a subscription that starts in a trial that is off is charged at once
    Response set_trials(const Request &request, const json &wanted)
    {
        json trials = ansekai::core::parse_json(ansekai::site::settings()->trials);

        if (!wanted.is_object() || wanted.empty())
        {
            return error_response(400, "invalid_trials");
        }

        if (!trials.is_object())
        {
            trials = json::object();
        }

        for (const auto &[plan, on] : wanted.items())
        {
            if (!ansekai::auth::choosable_plan(plan) || !ansekai::auth::paid_plan(plan) || !on.is_boolean())
            {
                return error_response(400, "invalid_trials");
            }

            trials[plan] = on;
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET trials = $1::jsonb", {trials.dump()});
        ansekai::site::load(database);

        return admin_payments(request);
    }

    // The paid plans and both intervals, each place the admin picks a price for
    std::vector<std::pair<std::string, std::string>> price_places()
    {
        std::vector<std::pair<std::string, std::string>> places;

        for (const auto &plan : ansekai::auth::living_plans())
        {
            if (plan.cents > 0)
            {
                places.emplace_back(plan.id, "month");
                places.emplace_back(plan.id, "year");
            }
        }

        return places;
    }

    // A price of Paddle as the admin picks it: what it costs, how often and its trial
    json price_offer(const json &price)
    {
        const json unit = price.value("unit_price", json::object());
        const json cycle = price.value("billing_cycle", json(nullptr));
        const json trial = price.value("trial_period", json(nullptr));
        std::string product = text(price.value("product", json::object()), "name");
        std::string amount = text(unit, "amount");

        return {{"id", text(price, "id")},
                {"name", product.empty() ? text(price, "description") : product + " · " + text(price, "description")},
                {"cents", amount.empty() || !std::ranges::all_of(amount, ::isdigit) || amount.size() > 15 ? 0 : std::stoll(amount)},
                {"currency", text(unit, "currency_code")},
                {"interval", cycle.is_object() ? text(cycle, "interval") : ""},
                {"frequency", cycle.is_object() ? cycle.value("frequency", 0) : 0},
                {"trial", trial.is_object() && trial.value("frequency", 0) > 0 ? json{{"interval", text(trial, "interval")}, {"frequency", trial.value("frequency", 0)}} : json(nullptr)}};
    }

    // The prices of one environment for the admin: what it sells now, where they come from, and the prices of Paddle it can pick from
    Response admin_prices(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        std::string environment = request.query_value("environment");

        if (environment != "sandbox" && environment != "production")
        {
            return error_response(400, "invalid_environment");
        }

        const Account &chosen = environment == "production" ? settings.production : settings.sandbox;
        json places = json::array();

        for (const auto &[plan, interval] : price_places())
        {
            json place = {{"plan", plan}, {"interval", interval}, {"id", ""}, {"again", ""}};

            for (const auto &price : prices_of(chosen))
            {
                if (price.plan == plan && price.interval == interval)
                {
                    place["id"] = price.id;
                    place["again"] = price.again;
                }
            }

            places.push_back(place);
        }

        json picked = picked_prices(environment);
        bool from_env = picked.is_null() || prices_from(picked.value("sell", json::array())).empty();
        json available = json::array();

        // Only an environment with its key can be asked, the admin sees why the list is empty
        if (!chosen.keys)
        {
            return {.body = json{{"environment", environment}, {"fromEnv", from_env}, {"places", places}, {"available", available}, {"keys", false}}.dump()};
        }

        auto answer = paddle::call_in(environment, "GET", "/prices?status=active&recurring=true&include=product&per_page=200");

        if (answer.status != 200 || !answer.body.is_array())
        {
            return {.status = 502, .body = json{{"error", "paddle_error"}, {"message", paddle::problem(answer)}}.dump()};
        }

        for (const auto &price : answer.body)
        {
            json offer = price_offer(price);

            if (offer["frequency"] == 1 && (offer["interval"] == "month" || offer["interval"] == "year"))
            {
                available.push_back(offer);
            }
        }

        return {.body = json{{"environment", environment}, {"fromEnv", from_env}, {"places", places}, {"available", available}, {"keys", true}}.dump()};
    }

    // The admin picks the prices an environment sells, like {"environment": "production", "sell": [{"plan", "interval", "id", "again"}]}; a sell of null goes back to the env file.
    // Each is asked of Paddle first: an active price that renews every month or year, the one without a trial costs the same. The prices replaced stay known,
    // the subscriptions on them keep their plan. A price is money, so the admin email hears of it like a switch of the environment
    Response set_prices(const Request &request, const ansekai::auth::User &admin, const json &body)
    {
        std::string environment = text(body, "environment");

        if (environment != "sandbox" && environment != "production")
        {
            return error_response(400, "invalid_environment");
        }

        if (admin.email.empty())
        {
            return error_response(409, "admin_email_required");
        }

        const Account &chosen = environment == "production" ? settings.production : settings.sandbox;

        if (!chosen.keys)
        {
            return error_response(409, "payments_not_configured");
        }

        const json &wanted = body["sell"];
        std::vector<Price> sell;

        if (!wanted.is_null())
        {
            if (!wanted.is_array() || wanted.empty())
            {
                return error_response(400, "invalid_prices");
            }

            auto places = price_places();

            for (const auto &item : wanted)
            {
                Price price{text(item, "plan"), text(item, "interval"), text(item, "id"), text(item, "again")};
                bool taken = std::ranges::any_of(sell, [&](const Price &other) { return other.plan == price.plan && other.interval == price.interval; });

                if (!std::ranges::contains(places, std::pair(price.plan, price.interval)) || taken || !price.id.starts_with("pri_") ||
                    (!price.again.empty() && (!price.again.starts_with("pri_") || price.again == price.id)))
                {
                    return error_response(400, "invalid_prices");
                }

                auto main = paddle::call_in(environment, "GET", "/prices/" + price.id);
                json offer = main.status == 200 ? price_offer(main.body) : json(nullptr);

                if (main.status != 200 || text(main.body, "status") != "active" || offer["interval"] != price.interval || offer["frequency"] != 1)
                {
                    return {.status = 400, .body = json{{"error", "price_not_sold"}, {"price", price.id}}.dump()};
                }

                if (!price.again.empty())
                {
                    auto again = paddle::call_in(environment, "GET", "/prices/" + price.again);
                    json other = again.status == 200 ? price_offer(again.body) : json(nullptr);

                    if (again.status != 200 || text(again.body, "status") != "active" || other["interval"] != price.interval || other["frequency"] != 1 ||
                        !other["trial"].is_null() || other["cents"] != offer["cents"] || other["currency"] != offer["currency"])
                    {
                        return {.status = 400, .body = json{{"error", "price_not_same"}, {"price", price.again}}.dump()};
                    }
                }

                sell.push_back(std::move(price));
            }
        }

        // Every price sold before that isn't sold now becomes old, its subscriptions keep coming in
        json stored = ansekai::core::parse_json(ansekai::site::settings()->prices);
        json picked = picked_prices(environment);
        std::vector<Price> old = picked.is_null() ? std::vector<Price>{} : prices_from(picked.value("old", json::array()));
        auto selling = sell.empty() ? chosen.env_prices : sell;

        for (Price price : prices_of(chosen))
        {
            price.replaced_at = now_seconds();
            old.push_back(std::move(price));
        }

        std::erase_if(old, [&](const Price &price) { return std::ranges::any_of(selling, [&](const Price &other) { return other.id == price.id && other.again == price.again; }); });

        // One entry for each price, the newest place it had
        std::vector<Price> kept;

        for (auto it = old.rbegin(); it != old.rend(); ++it)
        {
            if (!std::ranges::any_of(kept, [&](const Price &price) { return price.id == it->id && price.again == it->again; }))
            {
                kept.push_back(*it);
            }
        }

        if (!stored.is_object())
        {
            stored = json::object();
        }

        stored[environment] = {{"sell", prices_json(sell)}, {"old", prices_json(kept)}};

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET prices = $1::jsonb", {stored.dump()});
        ansekai::site::load(database);

        {
            std::scoped_lock lock(offers_mutex);
            offers_environment.clear();
            offers_tried.clear();
            offers_changed++;
        }

        auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());

        ansekai::mail::send_to_user(database, admin.id, ansekai::mail::templates::kPaymentsChanged,
                                    {{"prices", environment}, {"time", std::format("{:%Y-%m-%d %H:%M}", now)}, {"address", request.peer}});
        std::cerr << "the prices of the " << environment << " of Paddle were " << (sell.empty() ? "given back to the env file" : "changed") << " by the admin from " << request.peer
                  << std::endl;

        return admin_payments(request);
    }

    // Moving payments between the sandbox and production: only an admin with an email does it and that email hears of it,
    // a switch nobody is told about would be the quietest way to take the money of a site
    Response switch_payments(const Request &request)
    {
        auto admin = ansekai::site::admin_of(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (ansekai::auth::is_json(request) && body.is_object() && body.contains("enabled"))
        {
            return turn_payments(request, *admin, body["enabled"]);
        }

        if (ansekai::auth::is_json(request) && body.is_object() && body.contains("note"))
        {
            return set_payments_note(request, body["note"]);
        }

        if (ansekai::auth::is_json(request) && body.is_object() && body.contains("requests"))
        {
            return open_plan_requests(request, body["requests"]);
        }

        if (ansekai::auth::is_json(request) && body.is_object() && body.contains("trials"))
        {
            return set_trials(request, body["trials"]);
        }

        if (ansekai::auth::is_json(request) && body.is_object() && body.contains("sell"))
        {
            return set_prices(request, *admin, body);
        }

        std::string environment = text(body, "environment");

        if (!ansekai::auth::is_json(request) || (environment != "sandbox" && environment != "production"))
        {
            return error_response(400, "invalid_environment");
        }

        if (admin->email.empty())
        {
            return error_response(409, "admin_email_required");
        }

        if (!configured(environment == "production" ? settings.production : settings.sandbox))
        {
            return error_response(409, "payments_not_configured");
        }

        if (paddle::environment() == environment)
        {
            return admin_payments(request);
        }

        auto &database = ansekai::db::thread_connection();
        std::vector<std::pair<std::string, std::string>> changed;

        database.query("UPDATE site_settings SET paddle_environment = $1", {environment});
        ansekai::site::load(database);
        counted::follow(database, running_environment());
        let_everyone_go(database);

        // The plans follow the subscriptions of the environment that runs now, one of the other gives nothing anymore
        for (const auto &row : database.query("SELECT DISTINCT user_id FROM billing_subscriptions"))
        {
            Transaction transaction(database);

            if (auto plan = settle_account(database, *row[0]))
            {
                changed.emplace_back(*row[0], *plan);
            }

            transaction.commit();
        }

        announce(database, changed);

        auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());

        ansekai::mail::send_to_user(database, admin->id, ansekai::mail::templates::kPaymentsChanged,
                                    {{"environment", environment}, {"time", std::format("{:%Y-%m-%d %H:%M}", now)}, {"address", request.peer}});
        std::cerr << "payments moved to the " << environment << " of Paddle by the admin from " << request.peer << std::endl;

        return admin_payments(request);
    }
} // namespace

/**
 * Read the settings of Paddle
 */
void ansekai::billing::configure(const core::Config &config)
{
    paddle::configure(config);

    auto read = [](const char *environment, const core::Config::PaddleAccount &given)
    {
        Account account;

        account.environment = environment;
        account.client_token = given.client_token;
        account.webhook_secret = given.webhook_secret;
        account.usage_product = given.usage_product;

        // A secret is one word: spaces around it are left out, anything after a space inside it, like a comment, is a mistake of the env file
        account.webhook_secret.erase(0, account.webhook_secret.find_first_not_of(" \t\r\n"));
        account.webhook_secret.erase(account.webhook_secret.find_last_not_of(" \t\r\n") + 1);

        if (account.webhook_secret.find_first_of(" \t#\"'") != std::string::npos)
        {
            std::cerr << "the webhook secret of the " << environment << " of Paddle has a space, a # or a quote in it, Paddle's secret has none: check the line of the env file"
                      << std::endl;
        }

        account.env_prices = parse_prices(given.prices);
        account.keys = !given.api_key.empty() && !account.webhook_secret.empty();

        return account;
    };

    settings.usage_every = std::chrono::seconds(config.billing_usage_seconds);
    settings.check_every = std::chrono::seconds(config.billing_check_seconds);
    settings.week = std::chrono::seconds(config.billing_week_seconds);
    counted::configure(settings.usage_every);
    settings.sandbox = read("sandbox", config.paddle_sandbox);
    settings.production = read("production", config.paddle_production);

    // Customers and subscriptions from before the environments belong to the one of the env file
    auto &database = ansekai::db::thread_connection();

    database.query("UPDATE billing_customers SET environment = $1 WHERE environment = ''", {config.paddle_environment});
    database.query("UPDATE billing_subscriptions SET environment = $1 WHERE environment = ''", {config.paddle_environment});
}

bool ansekai::billing::enabled()
{
    return configured(account()) && ansekai::site::settings()->payments_enabled;
}

// One paid on Live and then moved to Solo keeps the credit of Live for the month
std::string ansekai::billing::plan_of_month(Database &database, const std::string &user_id, const std::string &month, const std::string &current)
{
    auto [from, until] = ansekai::billing::money::month_range(month);
    std::vector<std::string> had;

    for (const auto &row : database.query("SELECT plan FROM plan_history WHERE user_id = $1 AND since < $3::timestamptz "
                                          "AND since >= COALESCE((SELECT max(since) FROM plan_history WHERE user_id = $1 AND since <= $2::timestamptz), '-infinity')",
                                          {user_id, from, until}))
    {
        had.push_back(*row[0]);
    }

    return ansekai::billing::money::plan_of_month(had, current);
}

void ansekai::billing::refresh_limits(Database &database, const std::string &user_id)
{
    static_cast<void>(rewrite_rules(database, user_id));
}

ansekai::billing::Gift ansekai::billing::give_plan(Database &database, const std::string &user_id, const std::string &plan, int months, const std::string &given_by, const std::string &source)
{
    if (!ansekai::auth::choosable_plan(plan) || !ansekai::auth::paid_plan(plan) || months < 1 || months > kMaxGiftMonths)
    {
        return Gift::Invalid;
    }

    std::vector<std::pair<std::string, std::string>> changed;

    {
        Transaction transaction(database);

        // Held before the account, a delete of the plan at the same moment finds this gift or this finds no plan
        if (!ansekai::auth::plan_store::hold(database, plan))
        {
            return Gift::Invalid;
        }

        auto current = database.query("SELECT plan FROM users WHERE id = $1 FOR NO KEY UPDATE", {ansekai::db::id(user_id)});

        if (current.empty())
        {
            return Gift::UnknownUser;
        }

        bool before = !source.empty() && !database.query("SELECT 1 FROM plan_gifts WHERE source = $1", {source}).empty();

        // A gift of a plan the account has already, apart from one that runs and gets longer, gives it nothing. Neither does one for an account without limits,
        // whose plan has no price to compare
        if (!before && (rank(plan) <= rank(*current.front()[0]) || *current.front()[0] == ansekai::auth::kUnlimited) &&
            database.query("SELECT 1 FROM plan_gifts WHERE user_id = $1 AND plan = $2 AND ends_at > now()", {user_id, plan}).empty())
        {
            return Gift::NotAbove;
        }

        // A gift of the plan that runs goes on after it, another plan runs beside it and the better one counts
        if (!before)
        {
            database.query("INSERT INTO plan_gifts (user_id, plan, starts_at, ends_at, given_by, source) "
                           "SELECT $1::uuid, $2, s, s + make_interval(months => $3::int), NULLIF($4, '')::uuid, NULLIF($5, '') "
                           "FROM (SELECT COALESCE(max(ends_at) FILTER (WHERE ends_at > now()), now()) AS s FROM plan_gifts WHERE user_id = $1::uuid AND plan = $2) t",
                           {user_id, plan, std::to_string(months), given_by, source});
        }

        if (auto settled = settle_account(database, user_id))
        {
            changed.emplace_back(user_id, *settled);
        }
        else if (before)
        {
            // The server stopped after it was given, maybe before anybody heard of the plan
            changed.emplace_back(user_id, *current.front()[0]);
        }

        transaction.commit();
    }

    refresh_limits(database, user_id);
    announce(database, changed, source.empty());

    return Gift::Done;
}

ansekai::billing::Gift ansekai::billing::give_balance(Database &database, const std::string &user_id, int64_t cents, const std::string &source)
{
    if (cents < kMinGiftCents || cents > kMaxGiftCents || source.empty() || !enabled())
    {
        return Gift::Invalid;
    }

    if (database.query("SELECT 1 FROM users WHERE id = $1", {ansekai::db::id(user_id)}).empty())
    {
        return Gift::UnknownUser;
    }

    database.query("INSERT INTO balance_entries (user_id, environment, kind, cents, source) VALUES ($1, $2, 'gift', $3, $4) ON CONFLICT (source) DO NOTHING",
                   {user_id, account().environment, std::to_string(cents), source});

    // What it may spend grows with it, its servers hear that like after a top-up
    refresh_rules(database, user_id);

    return Gift::Done;
}

ansekai::billing::Cancel ansekai::billing::cancel_plan(Database &database, const std::string &user_id)
{
    auto current = database.query("SELECT plan FROM users WHERE id = $1", {ansekai::db::id(user_id)});

    if (current.empty())
    {
        return Cancel::UnknownUser;
    }

    const std::string &id = user_id;
    bool known = !database.query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 UNION ALL SELECT 1 FROM plan_gifts WHERE user_id = $1 LIMIT 1", {id}).empty();

    if (!ansekai::auth::paid_plan(*current.front()[0]) && !running_subscription(database, id))
    {
        return Cancel::NothingToCancel;
    }

    // Every subscription that runs is canceled at once, not at the end of its period: a second one, like from a checkout made twice, would keep
    // the plan. What is owed above the plan is charged first like in a cancel of the owner
    if (enabled())
    {
        auto running = database.query("SELECT id FROM billing_subscriptions WHERE user_id = $1 AND environment = $2 AND status IN " ANSEKAI_RUNNING
                                      " ORDER BY updated_at DESC",
                                      {id, account().environment});

        if (!running.empty())
        {
            if (auto charge = add_charge(database, id, "cancel"))
            {
                send_charge(database, *charge);
            }
        }

        for (const auto &row : running)
        {
            auto answer = paddle::call("POST", "/subscriptions/" + *row[0] + "/cancel", {{"effective_from", "immediately"}});

            if (answer.status != 200)
            {
                return Cancel::PaddleFailed;
            }

            take_answer(database, answer.body);

            // Paddle ended it: an answer this server couldn't keep, like one of a price it sells no more, mustn't leave it running here,
            // and an older event that comes late can't start it again
            database.query("UPDATE billing_subscriptions SET status = 'canceled', paid_plan = NULL, paid_until = NULL, updated_at = GREATEST(updated_at, now()) "
                           "WHERE id = $1 AND status IN " ANSEKAI_RUNNING,
                           {*row[0]});
        }
    }

    std::vector<std::pair<std::string, std::string>> changed;

    {
        Transaction transaction(database);

        database.query("UPDATE plan_gifts SET ends_at = now(), ended = true WHERE user_id = $1 AND ends_at > now()", {id});

        if (auto settled = settle_account(database, id))
        {
            changed.emplace_back(id, *settled);
        }
        else if (!known && ansekai::auth::paid_plan(*database.query("SELECT plan FROM users WHERE id = $1 FOR NO KEY UPDATE", {id}).front()[0]))
        {
            // A plan from before gifts, nothing else holds it
            database.query("UPDATE users SET plan = 'solo', account_revision = account_revision + 1 WHERE id = $1", {id});
            changed.emplace_back(id, "solo");
        }

        transaction.commit();
    }

    refresh_limits(database, id);
    announce(database, changed);

    return Cancel::Done;
}

bool ansekai::billing::subscribed(Database &database, const std::string &user_id)
{
    return enabled() && running_subscription(database, user_id).has_value();
}

/**
 * Add the routes of payments
 */
void ansekai::billing::add_routes(Router &router)
{
    router.add("GET", "/api/billing", state, RouteMode::Blocking);
    router.add("GET", "/api/billing/offers", public_offers, RouteMode::Blocking);
    router.add("POST", "/api/billing/checkout", checkout, RouteMode::Blocking);
    router.add("POST", "/api/billing/cancel", [](const Request &request) { return cancel(request, true); }, RouteMode::Blocking);
    router.add("POST", "/api/billing/resume", [](const Request &request) { return cancel(request, false); }, RouteMode::Blocking);
    router.add("POST", "/api/billing/portal", portal, RouteMode::Blocking);
    router.add("POST", "/api/billing/retry", retry_charges, RouteMode::Blocking);
    router.add("POST", "/api/billing/topup", topup, RouteMode::Blocking);
    router.add("POST", "/api/billing/extra-regions", set_extra_regions, RouteMode::Blocking);
    router.add("POST", "/api/billing/stops", set_stops, RouteMode::Blocking);
    router.add("GET", "/api/billing/spend", spend, RouteMode::Blocking);
    router.add("POST", "/api/billing/paddle", webhook, RouteMode::Blocking);
    router.add("GET", "/api/admin/payments", admin_payments, RouteMode::Blocking);
    router.add("GET", "/api/admin/payments/prices", admin_prices, RouteMode::Blocking);
    router.add("GET", "/api/admin/revenue", admin_revenue, RouteMode::Blocking);
    router.add("POST", "/api/billing/limit", set_account_limit, RouteMode::Blocking);
    router.add("POST", "/api/billing/game-limit", set_game_limit, RouteMode::Blocking);
    router.add("POST", "/api/admin/payments", switch_payments, RouteMode::Blocking);
}

namespace
{
    // One round of the billing thread, each part goes on when another fails
    void run_round(std::chrono::steady_clock::time_point &next_usage, std::chrono::steady_clock::time_point &next_check, std::string &synced)
    {
        // Payments that were turned on or off since the last start change the rules of every account, and so does a new month
        if (ansekai::site::settings()->role == "main")
        {
            try
            {
                auto &database = ansekai::db::thread_connection();

                counted::follow(database, running_environment());
                tell_homes(database);

                // Written until it worked once: a round that fails in the middle is done again by the next one
                if (counted::measure_all(database))
                {
                    synced.clear();
                }

                if (std::string month = month_now(database); synced != month)
                {
                    refresh_everyone(database);
                    counted::forget_closed(database);
                    synced = month;
                }

                counted::for_moved([&database](const std::string &account) { refresh_rules(database, account); });
            }
            catch (const std::exception &error)
            {
                std::cerr << "writing the overage rules failed: " << error.what() << std::endl;
            }
        }

        if (ansekai::site::settings()->role == "main")
        {
            try
            {
                end_gifts(ansekai::db::thread_connection());
            }
            catch (const std::exception &error)
            {
                std::cerr << "ending the gifts of plans failed: " << error.what() << std::endl;
            }
        }

        // A node keeps no accounts of its own, the main bills them all
        if (!ansekai::billing::enabled() || ansekai::site::settings()->role != "main")
        {
            return;
        }

        try
        {
            run_once(ansekai::db::thread_connection(), next_usage, next_check);
        }
        catch (const std::exception &error)
        {
            std::cerr << "billing failed: " << error.what() << std::endl;
        }
    }
} // namespace

/**
 * Keep the plans and the charges right while the server runs
 */
void ansekai::billing::run(std::stop_token stop)
{
    std::unique_lock lock(run_mutex);
    auto next_usage = std::chrono::steady_clock::now();
    auto next_check = std::chrono::steady_clock::now();

    std::string synced; // The month the rules of every account were written in, a new month starts their credit again
    std::jthread prices([](std::stop_token ending) { keep_offers(ending); });

    while (true)
    {
        run_wake.wait_for(lock, stop, kRunEvery, [] { return run_wanted; });

        if (stop.stop_requested())
        {
            return;
        }

        run_wanted = false;
        lock.unlock();
        run_round(next_usage, next_check, synced);
        lock.lock();
    }
}

