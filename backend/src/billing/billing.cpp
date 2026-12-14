#include "ansekai/billing/billing.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/legal.hpp"
#include "ansekai/site/notify.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/spend.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <format>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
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
constexpr size_t kPaymentsNoteMax = 500; // The note of the checkout while payments are off, a few sentences
constexpr std::chrono::minutes kOffersFor(10); // Prices and trials are read from Paddle, a change there shows on the site after this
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
    };

    // A Paddle account of one environment, the sandbox to try and production to sell
    struct Account
    {
        std::string environment;
        std::string client_token;
        std::string webhook_secret;
        std::string usage_product;
        std::vector<Price> prices;
        bool configured = false;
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
    std::mutex offers_mutex;
    json offers = nullptr;
    std::string offers_environment; // The prices of the sandbox are not those of production
    std::chrono::steady_clock::time_point offers_until;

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

    bool is_uuid(std::string_view text)
    {
        return text.size() == 36 && std::ranges::all_of(text, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) || c == '-'; });
    }

    // What a plan costs a month decides which way a change goes, a plan that isn't known is below every plan
    int rank(const std::string &plan)
    {
        auto found = ansekai::auth::find_plan(plan);

        return found ? found->dollars : -1;
    }

    std::string plan_name(std::string id)
    {
        if (!id.empty())
        {
            id[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(id[0])));
        }

        return id;
    }

    const Price *price_of(const std::string &plan, const std::string &interval)
    {
        auto found = std::ranges::find_if(account().prices, [&](const Price &price) { return price.plan == plan && price.interval == interval; });

        return found == account().prices.end() ? nullptr : &*found;
    }

    const Price *price_by_id(const std::string &id)
    {
        auto found = std::ranges::find(account().prices, id, &Price::id);

        return found == account().prices.end() ? nullptr : &*found;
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

            start = end == std::string::npos ? text.size() : end + 1;

            if (second == std::string::npos)
            {
                throw std::runtime_error("ANSEKAI_PADDLE_PRICES takes plan:interval:price_id split by commas, " + entry + " isn't one");
            }

            Price price{entry.substr(0, first), entry.substr(first + 1, second - first - 1), entry.substr(second + 1)};

            if (!ansekai::auth::choosable_plan(price.plan) || rank(price.plan) <= 0 || (price.interval != "month" && price.interval != "year") || !price.id.starts_with("pri_"))
            {
                throw std::runtime_error("ANSEKAI_PADDLE_PRICES has " + entry + ", a paid plan with month or year and a price id of Paddle is wanted");
            }

            prices.push_back(std::move(price));
        }

        return prices;
    }

    std::optional<Subscription> running_subscription(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT " ANSEKAI_SUBSCRIPTION_COLUMNS " FROM billing_subscriptions WHERE user_id = $1 AND environment = $2 AND status IN " ANSEKAI_RUNNING
                                   " ORDER BY updated_at DESC LIMIT 1",
                                   {user_id, account().environment});

        if (rows.empty())
        {
            return std::nullopt;
        }

        const auto &row = rows.front();

        return Subscription{*row[0], *row[1], *row[2], *row[3], value_or_empty(row[4]), value_or_empty(row[5]), value_or_empty(row[6]), value_or_empty(row[7]),
                            value_or_empty(row[8]), value_or_empty(row[9])};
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
        if (database.query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 UNION ALL SELECT 1 FROM plan_gifts WHERE user_id = $1 LIMIT 1", {user_id}).empty())
        {
            return std::nullopt;
        }

        auto rows = database.query("SELECT plan, status, CASE WHEN paid_until > now() THEN paid_plan END FROM billing_subscriptions WHERE user_id = $1 AND environment = $2",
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

        for (const auto &row : database.query("SELECT plan FROM plan_gifts WHERE user_id = $1 AND starts_at <= now() AND ends_at > now()", {user_id}))
        {
            if (rank(*row[0]) > rank(best))
            {
                best = *row[0];
            }
        }

        auto current = database.query("SELECT plan FROM users WHERE id = $1 FOR UPDATE", {user_id});

        // The admin gave this account everything, a subscription doesn't take it away
        if (current.empty() || *current.front()[0] == best || *current.front()[0] == ansekai::auth::kUnlimited)
        {
            return std::nullopt;
        }

        database.query("UPDATE users SET plan = $1, account_revision = account_revision + 1 WHERE id = $2", {best, user_id});

        return best;
    }

    // What follows a new plan, after its transaction is kept: loops take its limits, the home servers hear it, the owner gets a mail
    void announce(Database &database, const std::vector<std::pair<std::string, std::string>> &changed)
    {
        for (const auto &[user_id, plan] : changed)
        {
            // Games above the game limit of the new plan are locked, or let go when the plan grew: before the homes hear the account
            ansekai::games::enforce_game_limit(database, user_id);
            ansekai::loops::apply_plan(user_id);
            ansekai::network::homes::push_user(database, user_id);
            ansekai::mail::send_to_user(database, user_id, ansekai::mail::templates::kPlanChanged, {{"plan", plan_name(plan)}});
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
        const Price *price = nullptr;

        if (subscription.contains("items") && subscription["items"].is_array())
        {
            for (const auto &item : subscription["items"])
            {
                if (item.is_object() && item.contains("price"))
                {
                    price = price ? price : price_by_id(text(item["price"], "id"));
                }
            }
        }

        if (id.empty() || status.empty() || customer.empty() || updated.empty() || price == nullptr)
        {
            std::cerr << "a subscription of Paddle that isn't one of these plans was left: " << (id.empty() ? "no id" : id) << std::endl;
            return std::nullopt;
        }

        // The customer was made by this server, a customer made elsewhere is placed by the account the checkout carried
        auto owner = database.query("SELECT user_id FROM billing_customers WHERE customer_id = $1", {customer});
        std::string user_id = owner.empty() ? "" : *owner.front()[0];

        if (user_id.empty())
        {
            std::string carried = text(subscription.value("custom_data", json::object()), "user_id");

            if (!is_uuid(carried) || database.query("SELECT 1 FROM users WHERE id = $1", {carried}).empty())
            {
                std::cerr << "subscription " << id << " belongs to no account of this server" << std::endl;
                return std::nullopt;
            }

            user_id = carried;
            database.query("INSERT INTO billing_customers (user_id, customer_id, environment) VALUES ($1, $2, $3) ON CONFLICT DO NOTHING", {user_id, customer, account().environment});
        }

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

        // A subscription that ended pays for nothing anymore
        if (status == "canceled" || status == "paused")
        {
            database.query("UPDATE billing_subscriptions SET paid_plan = NULL, paid_until = NULL WHERE id = $1", {id});
        }

        return user_id;
    }

    // Keep what Paddle answered to a change and move the account to the plan that follows from it
    json rules_for(Database &database, const std::string &user_id);

    // Write the rules of an account again and tell the homes of its games when they changed
    void refresh_rules(Database &database, const std::string &user_id)
    {
        std::string rules = rules_for(database, user_id).dump();

        if (!database.query("UPDATE users SET spend_rules = $2::jsonb, account_revision = account_revision + 1 WHERE id = $1 AND spend_rules <> $2::jsonb RETURNING id",
                            {user_id, rules})
                 .empty())
        {
            ansekai::network::homes::push_user(database, user_id);
        }
    }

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

        if (owner)
        {
            refresh_rules(database, *owner);
        }

        announce(database, changed);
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

        database.query("INSERT INTO billing_customers (user_id, customer_id, environment) VALUES ($1, $2, $3) ON CONFLICT (user_id, environment) DO NOTHING",
                       {user.id, customer, account().environment});

        return *database.query("SELECT customer_id FROM billing_customers WHERE user_id = $1 AND environment = $2", {user.id, account().environment}).front()[0];
    }

    Response paddle_failed(const paddle::Answer &answer)
    {
        return {.status = 502, .body = json{{"error", "paddle_error"}, {"message", paddle::problem(answer)}}.dump()};
    }

    // The account, its plan and interval from a request of the panel, or what to answer instead
    struct Choice
    {
        ansekai::auth::User user;
        const Price *price = nullptr;
    };

    std::variant<Choice, Response> read_choice(const Request &request)
    {
        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        const Price *price = price_of(text(body, "plan"), text(body, "interval"));

        if (price == nullptr)
        {
            return error_response(400, "invalid_plan");
        }

        // Every purchase takes the terms and the refund policy again, the box is ticked or nothing is sold
        if (!ansekai::site::accepted_terms(body))
        {
            return error_response(400, "terms_required");
        }

        return Choice{*user, price};
    }

    // The prices of Paddle, read again after a while; the last ones stay while Paddle can't be reached
    json current_offers()
    {
        std::scoped_lock lock(offers_mutex);

        if (!offers.is_null() && offers_environment == account().environment && std::chrono::steady_clock::now() < offers_until)
        {
            return offers;
        }

        json read = json::object();

        for (const auto &price : account().prices)
        {
            auto answer = paddle::call("GET", "/prices/" + price.id);

            if (answer.status != 200)
            {
                offers_until = std::chrono::steady_clock::now() + std::chrono::minutes(1);
                return offers_environment == account().environment ? offers : json(nullptr);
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

        offers = read;
        offers_environment = account().environment;
        offers_until = std::chrono::steady_clock::now() + kOffersFor;

        return offers;
    }

    // What the site sells and for how much, for the pricing of the landing: no account needed, nothing of anyone in it
    Response public_offers(const Request &)
    {
        if (!ansekai::billing::enabled())
        {
            return {.body = json{{"enabled", false}}.dump()};
        }

        json intervals = json::object();

        for (const auto &price : account().prices)
        {
            intervals[price.plan].push_back(price.interval);
        }

        return {.body = json{{"enabled", true}, {"intervals", intervals}, {"offers", current_offers()}}.dump()};
    }

    // Where the account stands against its credit and overage limits, and the limit of each game
    json overage_json(Database &database, const std::string &user_id)
    {
        auto standing = ansekai::usage::standing_of(database, user_id);
        auto limit = database.query("SELECT overage_limit_cents FROM users WHERE id = $1", {user_id});
        auto subscription = running_subscription(database, user_id);
        json games = json::array();
        int64_t total = 0;

        for (const auto &row : database.query("SELECT id, name, overage_limit_cents FROM games WHERE owner_id = $1 AND deleted_at IS NULL ORDER BY created_at", {user_id}))
        {
            games.push_back({{"id", *row[0]}, {"name", *row[1]}, {"limit", std::stoll(*row[2])}});
            total += std::stoll(*row[2]);
        }

        return {{"credit", standing.credit},
                {"used", standing.used},
                {"overage", standing.overage},
                {"reached", standing.reached},
                {"limit", limit.empty() ? 0 : std::stoll(*limit.front()[0])},
                {"gamesLimit", total},
                {"chargeable", subscription && subscription->status == "active"},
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

        auto cents = read_cents(json::parse(request.body, nullptr, false), "cents");

        if (!ansekai::auth::is_json(request) || !cents)
        {
            return error_response(400, "invalid_limit");
        }

        auto &database = ansekai::db::thread_connection();

        {
            Transaction transaction(database);

            database.query("SELECT 1 FROM users WHERE id = $1 FOR UPDATE", {user->id});

            int64_t games = std::stoll(*database.query("SELECT COALESCE(sum(overage_limit_cents), 0) FROM games WHERE owner_id = $1 AND deleted_at IS NULL", {user->id}).front()[0]);

            if (*cents < games)
            {
                return {.status = 409, .body = json{{"error", "limit_below_games"}, {"games", games}}.dump()};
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

        json body = json::parse(request.body, nullptr, false);
        auto cents = read_cents(body, "cents");
        std::string game = text(body, "gameId");

        if (!ansekai::auth::is_json(request) || !cents || game.size() != 36)
        {
            return error_response(400, "invalid_limit");
        }

        auto &database = ansekai::db::thread_connection();

        {
            Transaction transaction(database);
            auto limit = database.query("SELECT overage_limit_cents FROM users WHERE id = $1 FOR UPDATE", {user->id});

            // Only the owner decides what its money pays for
            if (database.query("SELECT 1 FROM games WHERE id::text = $1 AND owner_id = $2 AND deleted_at IS NULL", {game, user->id}).empty())
            {
                return error_response(404, "game_not_found");
            }

            int64_t account_limit = std::stoll(*limit.front()[0]);
            int64_t others = std::stoll(*database.query("SELECT COALESCE(sum(overage_limit_cents), 0) FROM games WHERE owner_id = $1 AND deleted_at IS NULL AND id::text <> $2",
                                                        {user->id, game})
                                             .front()[0]);

            if (others + *cents > account_limit)
            {
                return {.status = 409, .body = json{{"error", "limit_above_account"}, {"account", account_limit}, {"left", std::max<int64_t>(account_limit - others, 0)}}.dump()};
            }

            database.query("UPDATE games SET overage_limit_cents = $2 WHERE id::text = $1", {game, std::to_string(*cents)});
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

        auto stops = database.query("SELECT stop_regions_cents, stop_game_cents FROM users WHERE id = $1", {user_id});

        return {{"cents", balance_of(database, user_id)},
                {"stopRegionsCents", stops.empty() ? 0 : std::stoll(*stops.front()[0])},
                {"stopGameCents", stops.empty() ? 0 : std::stoll(*stops.front()[1])},
                {"amounts", kTopups},
                {"minCents", kMinTopup},
                {"maxCents", kMaxTopup},
                {"topups", topups}};
    }

    // Money paid ahead: Paddle gets a transaction of the amount and Paddle.js opens its checkout with it,
    // the webhook puts it on the balance once it is paid
    Response topup(const Request &request)
    {
        if (!ansekai::billing::enabled())
        {
            return error_response(404, "payments_off");
        }

        json body = json::parse(request.body, nullptr, false);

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

        json body = json::parse(request.body, nullptr, false);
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
        json body = json::parse(request.body, nullptr, false);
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
                             {"usedCents", ansekai::usage::standing_of(database, user->id).used},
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
        auto subscription = running_subscription(database, user->id);
        json intervals = json::object();
        json charges = json::array();

        for (const auto &price : account().prices)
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

        return {.body = json{{"enabled", true},
                             {"environment", account().environment},
                             {"clientToken", account().client_token},
                             {"intervals", intervals},
                             {"offers", current_offers()},
                             {"subscription", subscription ? subscription_json(*subscription) : json(nullptr)},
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

        auto customer = customer_of(database, user);

        if (!customer)
        {
            return error_response(502, "paddle_error");
        }

        ansekai::site::record_acceptance(database, user.id, user.email, "purchase", price->plan + ":" + price->interval, request.peer);

        return {.body = json{{"customerId", *customer}, {"priceId", price->id}, {"userId", user.id}}.dump()};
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
        auto subscription = running_subscription(database, user->id);

        if (!subscription)
        {
            return error_response(409, "not_subscribed");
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
        auto answer = stop ? paddle::call("POST", "/subscriptions/" + subscription->id + "/cancel", {{"effective_from", "next_billing_period"}})
                           : paddle::call("PATCH", "/subscriptions/" + subscription->id, {{"scheduled_change", nullptr}});

        if (answer.status != 200)
        {
            return paddle_failed(answer);
        }

        take_answer(database, answer.body);

        return {.body = json{{"subscription", subscription_json(*running_subscription(database, user->id))}}.dump()};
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

        auto subscription = running_subscription(database, user->id);
        json body = subscription ? json{{"subscription_ids", json::array({subscription->id})}} : json::object();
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

    // A charge of use above the plan went through: its transaction is kept with the charge, a refund of it names that transaction
    // Paddle doesn't give the transaction when it takes the charge, it is the oldest charge of the subscription with that amount and no transaction yet
    void take_transaction(Database &database, const json &transaction)
    {
        keep_transaction(database, transaction);

        if (take_topup(database, transaction))
        {
            return;
        }

        if (text(transaction, "origin") != "subscription_charge" || text(transaction, "subscription_id").empty())
        {
            return;
        }

        const json details = transaction.value("details", json::object());
        int64_t subtotal = amount_of(details.value("totals", json::object()), "subtotal");

        database.query("UPDATE overage_charges SET transaction_id = $1, updated_at = now() WHERE id = (SELECT id FROM overage_charges "
                       "WHERE subscription_id = $2 AND transaction_id = '' AND status = 'charged' AND cents = $3 ORDER BY id LIMIT 1) "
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
            if (other.configured && paddle::signed_by_paddle(request.header("Paddle-Signature"), request.body, other.webhook_secret, now))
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

        json event = json::parse(request.body, nullptr, false);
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

        // A subscription that starts, ends or falls behind changes what the account may spend above its plan
        if (owner)
        {
            refresh_rules(database, *owner);
        }

        for (const auto &[user_id, cents] : paid_topups)
        {
            ansekai::site::notify::tell(database, user_id, ansekai::site::notify::kTopup, std::format("${:.2f} was added to your balance", static_cast<double>(cents) / 100.0),
                                        std::format("Your balance is ${:.2f} now.", static_cast<double>(balance_of(database, user_id)) / 100.0));
        }

        paid_topups.clear();

        // So does a top-up paid or given back
        if (type == "transaction.completed" || type.starts_with("adjustment."))
        {
            std::string transaction_id = text(event["data"], type == "transaction.completed" ? "id" : "transaction_id");

            for (const auto &row : database.query("SELECT user_id FROM balance_topups WHERE transaction_id = $1", {transaction_id}))
            {
                refresh_rules(database, *row[0]);
            }
        }

        announce(database, changed);

        return {.body = "{}"};
    }

    // The rules of an account as every server applies them: the credit of its plan and the overage limits,
    // which allow nothing while no subscription can be charged: none, one in its trial or one behind on its payment
    json rules_for(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT plan, overage_limit_cents FROM users WHERE id = $1", {user_id});

        if (rows.empty())
        {
            return json::object();
        }

        auto plan = ansekai::auth::find_plan(*rows.front()[0]);

        if (!ansekai::billing::enabled() || !plan || plan->id == ansekai::auth::kUnlimited)
        {
            return json{{"enforced", false}};
        }

        // Solo has no card: above its credit it spends the balance, what it took of it this month and what is left
        // A game that opens rooms everywhere makes the use outside its free regions count at the multiplier
        if (plan->id == "solo")
        {
            json extra = json::array();
            int regions = 0;
            json games = json::object();
            auto stops = database.query("SELECT stop_regions_cents, stop_game_cents FROM users WHERE id = $1", {user_id}).front();
            int64_t balance = balance_of(database, user_id);
            bool switched = false;

            // Down at the stop of the regions they open no new rooms, the ones that run end by themselves and still count at the multiplier
            for (const auto &row : database.query("SELECT id, COALESCE(cardinality(room_regions), 0) FROM games WHERE owner_id = $1 AND deleted_at IS NULL AND extra_regions", {user_id}))
            {
                switched = true;
                regions = std::max(regions, std::stoi(*row[1]));

                if (balance > std::stoll(*stops[0]))
                {
                    extra.push_back(*row[0]);
                }
            }

            int64_t taken = std::stoll(*database.query("SELECT COALESCE(sum((months ->> to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM'))::bigint), 0) FROM overage_charges "
                                                       "WHERE user_id = $1 AND environment = $2 AND transaction_id LIKE 'balance:%'",
                                                       {user_id, account().environment})
                                            .front()[0]);
            // Down at the stop of the game nothing new starts, what runs ends with what is left; at zero that stops too
            int64_t allowed = taken + std::max<int64_t>(balance - std::stoll(*stops[1]), 0);
            int64_t hard = taken + std::max<int64_t>(balance, 0);

            for (const auto &row : database.query("SELECT id FROM games WHERE owner_id = $1 AND deleted_at IS NULL", {user_id}))
            {
                games[*row[0]] = allowed;
            }

            return json{{"enforced", true},
                        {"credit", plan->included_cents},
                        {"account", allowed},
                        {"hard", hard},
                        {"games", games},
                        {"multiplier", switched ? ansekai::usage::region_multiplier(regions) : 1.0},
                        {"extraRegions", extra}};
        }

        auto subscription = running_subscription(database, user_id);
        bool chargeable = subscription && subscription->status == "active";
        json games = json::object();

        for (const auto &row : database.query("SELECT id, overage_limit_cents FROM games WHERE owner_id = $1 AND deleted_at IS NULL", {user_id}))
        {
            games[*row[0]] = chargeable ? std::stoll(*row[1]) : 0;
        }

        return json{{"enforced", true}, {"credit", plan->included_cents}, {"account", chargeable ? std::stoll(*rows.front()[1]) : 0}, {"games", games}};
    }

    void refresh_rules(Database &database, const std::string &user_id);

    // The rules of every account with a game, after payments were turned on, off or moved
    void refresh_everyone(Database &database)
    {
        for (const auto &row : database.query("SELECT DISTINCT owner_id FROM games WHERE deleted_at IS NULL"))
        {
            refresh_rules(database, *row[0]);
        }
    }

    // The months whose use is still charged: the one that runs and the two before, a rest under a dollar older than that is left
    std::vector<std::string> open_months(Database &database)
    {
        std::vector<std::string> months;

        for (const auto &row : database.query("SELECT to_char(date_trunc('month', now() AT TIME ZONE 'UTC') - n * interval '1 month', 'YYYY-MM') FROM generate_series(0, 2) n ORDER BY n DESC"))
        {
            months.push_back(*row[0]);
        }

        return months;
    }

    // What an account owes for use above its plan, by month: the use above the credit, at most its overage limit, less what was charged already
    // The servers see a limit reached within seconds, the little use past it is charged only if the developer raises the limit later
    std::map<std::string, int64_t> owed(Database &database, const std::string &user_id)
    {
        std::map<std::string, int64_t> months;
        auto rows = database.query("SELECT plan, overage_limit_cents FROM users WHERE id = $1", {user_id});

        if (rows.empty())
        {
            return months;
        }

        auto plan = ansekai::auth::find_plan(*rows.front()[0]);
        // Solo only ever pays from its balance, which its rules already keep it within
        int64_t limit = plan && plan->id == "solo" ? std::numeric_limits<int32_t>::max() : std::stoll(*rows.front()[1]);
        double multiplier = ansekai::usage::rules_of(database, user_id).multiplier;
        std::map<std::string, int64_t> charged;

        if (!plan || plan->id == ansekai::auth::kUnlimited)
        {
            return months;
        }

        for (const auto &row : database.query("SELECT m.key, sum(m.value::bigint) FROM overage_charges c, jsonb_each_text(c.months) m WHERE c.user_id = $1 GROUP BY m.key", {user_id}))
        {
            charged[*row[0]] = std::stoll(*row[1]);
        }

        for (const std::string &month : open_months(database))
        {
            int64_t used = std::llround(ansekai::usage::month_spend(database, user_id, month, plan->included_runs, multiplier).total * 100.0);
            int64_t over = std::min(std::max<int64_t>(used - plan->included_cents, 0), limit) - charged[month];

            if (over > 0)
            {
                months[month] = over;
            }
        }

        return months;
    }

    // Use above the plan is paid from the balance first, the oldest months and the oldest top-ups first, and what is left goes on to the card
    // It is kept as a charge already made, so it is never owed again; the account is locked meanwhile so a balance is never spent twice
    // Gives what is still owed by month
    std::map<std::string, int64_t> pay_from_balance(Database &database, const std::string &user_id, const char *reason)
    {
        Transaction transaction(database);

        database.query("SELECT 1 FROM users WHERE id = $1 FOR UPDATE", {user_id});

        auto months = owed(database, user_id);
        int64_t left = balance_of(database, user_id);
        std::map<std::string, int64_t> paid;
        int64_t used = 0;

        for (auto &[month, part] : months)
        {
            int64_t take = std::min(part, std::max<int64_t>(left - used, 0));

            if (take > 0)
            {
                paid[month] = take;
                part -= take;
                used += take;
            }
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

        // A balance that came from no top-up left, like a chargeback won back
        if (rest > 0)
        {
            database.query("INSERT INTO balance_entries (user_id, environment, kind, cents, source) VALUES ($1, $2, 'use', $3, $4)",
                           {user_id, account().environment, std::to_string(-rest), "use:" + charge});
        }

        transaction.commit();

        return months;
    }

    // Charge what an account owes in one go, the balance pays first; what is left waits for the next week while it is under a dollar
    // Gives the charge that was made for it, empty when there was nothing to charge
    std::optional<int64_t> add_charge(Database &database, const std::string &user_id, const char *reason)
    {
        auto months = pay_from_balance(database, user_id, reason);
        int64_t cents = 0;

        for (const auto &[month, part] : months)
        {
            cents += part;
        }

        if (cents < kMinimumCents)
        {
            return std::nullopt;
        }

        auto made = database.query("INSERT INTO overage_charges (user_id, environment, months, cents, reason) VALUES ($1, $2, $3::jsonb, $4, $5) RETURNING id",
                                   {user_id, account().environment, json(months).dump(), std::to_string(cents), reason});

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
            database.query("UPDATE overage_charges SET status = 'failed', attempts = $2, detail = 'the usage product of Paddle is not set', updated_at = now() WHERE id = $1",
                           {std::to_string(charge_id), std::to_string(kMaxChargeAttempts)});
            return false;
        }

        json items = json::array();

        for (const auto &[month, cents] : json::parse(*rows.front()[1]).items())
        {
            int month_number = std::stoi(month.substr(5, 2));
            std::string description = "Use above the " + plan_name(subscription->plan) + " plan in " + std::string(kMonthNames[month_number - 1]) + " " + month.substr(0, 4);

            items.push_back({{"quantity", 1},
                             {"price", {{"description", description},
                                        {"name", "Usage"},
                                        {"product_id", account().usage_product},
                                        {"tax_mode", "account_setting"},
                                        {"unit_price", {{"amount", std::to_string(cents.get<int64_t>())}, {"currency_code", "USD"}}}}}});
        }

        auto answer = paddle::call("POST", "/subscriptions/" + subscription->id + "/charge", {{"effective_from", "immediately"}, {"items", items}});
        bool done = answer.status == 200 || answer.status == 201;

        mark(done ? "charged" : "failed", done ? "" : paddle::problem(answer), subscription->id, true);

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

    // Solo pays the use above its credit from the balance as it goes, a part it couldn't pay waits for a top-up
    // Its rules follow: a new month starts its credit again and a top-up or a refund changes what it may spend
    void charge_solo(Database &database)
    {
        for (const auto &row : database.query("SELECT u.id FROM users u WHERE u.plan = 'solo' AND (EXISTS (SELECT 1 FROM balance_entries e WHERE e.user_id = u.id AND e.environment = $1) "
                                              "OR EXISTS (SELECT 1 FROM games g WHERE g.owner_id = u.id AND g.extra_regions))",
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

        return std::llround(ansekai::usage::month_spend(database, user_id, *rows.front()[1], plan ? plan->included_runs : 0, ansekai::usage::rules_of(database, user_id).multiplier).total * 100.0);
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
                                              "EXISTS (SELECT 1 FROM games g WHERE g.owner_id = u.id AND g.extra_regions AND g.deleted_at IS NULL) FROM users u "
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

            if (balance <= low)
            {
                notify::tell(database, user_id, notify::kBalanceLow, "Your balance is down to " + dollars(balance),
                             solo ? "More regions stop at " + dollars(stop_regions) + " and the game at " + dollars(stop_game) + ". Add balance to go on."
                                  : "Use above your plan goes to your card once it is gone.",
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
                           {user_id, month, std::to_string(standing.used)});
            database.query("DELETE FROM spend_samples WHERE user_id = $1 AND at < now() - interval '40 days'", {user_id});

            // The month so far against the curve the developer drew, or the month before going a quarter further
            double limit = spend_curve_at(database, user_id, settings[notify::kSpendFast]["curve"]);

            if (standing.used >= 100 && static_cast<double>(standing.used) > limit)
            {
                notify::tell(database, user_id, notify::kSpendFast, "Your games spend faster than your curve",
                             "The month cost " + dollars(standing.used) + " so far, your curve allows " + dollars(std::llround(limit)) + " by now.", true);
            }
            else
            {
                notify::clear(database, user_id, notify::kSpendFast);
            }
        }
    }

    // Use above the plan is charged every week from when the main first saw the subscription, and once more on the last day before a cancel;
    // a week under a dollar waits for the next one. A charge Paddle refused is tried again, an hour later each time
    void charge_usage(Database &database)
    {
        for (const auto &row : database.query("SELECT s.user_id, w.next_at IS NULL, "
                                              "COALESCE(s.cancel_at <= now() + interval '1 day' AND w.next_at <= s.cancel_at, false) "
                                              "FROM billing_subscriptions s LEFT JOIN overage_weeks w ON w.user_id = s.user_id "
                                              "WHERE s.environment = $1 AND s.status IN ('active', 'past_due') "
                                              "AND (w.next_at IS NULL OR w.next_at <= now() OR (s.cancel_at <= now() + interval '1 day' AND w.next_at <= s.cancel_at))",
                                              {account().environment}))
        {
            const std::string &user_id = *row[0];
            bool first = *row[1] == "t";
            bool last = *row[2] == "t";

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

        for (const auto &row : database.query("SELECT id FROM overage_charges WHERE environment = $1 AND status IN ('waiting', 'failed') AND attempts < $2 "
                                              "AND updated_at <= now() - interval '1 hour' * attempts",
                                              {account().environment, std::to_string(kMaxChargeAttempts)}))
        {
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

        announce(database, changed);

        for (const auto &[user_id, plan] : changed)
        {
            ansekai::billing::refresh_limits(database, user_id);
        }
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
            for (const auto &[month, cents] : owed(database, *row[0]))
            {
                usage += cents;
            }
        }

        auto balance = database.query("SELECT COALESCE(sum(cents) FILTER (WHERE kind = 'topup'), 0), COALESCE(-sum(cents) FILTER (WHERE kind = 'use'), 0), "
                                      "COALESCE(-sum(cents) FILTER (WHERE kind = 'refund'), 0), COALESCE(sum(cents), 0), count(DISTINCT user_id) FROM balance_entries WHERE environment = $1",
                                      {environment})
                           .front();
        auto first = database.query("SELECT to_char(min(completed_at) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM billing_transactions WHERE environment = $1", {environment});

        return {.body = json{{"environment", environment},
                             {"since", first.front()[0] ? json(*first.front()[0]) : json(nullptr)},
                             {"total", sums("")},
                             {"month", sums("AND t.completed_at >= date_trunc('month', now())")},
                             {"expected", {{"renewalsCents", renewals}, {"usageCents", usage}}},
                             {"balance", {{"addedCents", std::stoll(*balance[0])},
                                          {"spentCents", std::stoll(*balance[1])},
                                          {"refundedCents", std::stoll(*balance[2])},
                                          {"heldCents", std::stoll(*balance[3])},
                                          {"accounts", std::stoll(*balance[4])}}}}
                            .dump()};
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
                             {"sandbox", settings.sandbox.configured},
                             {"production", settings.production.configured},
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

        if (enabled && !account().configured)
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
        refresh_everyone(database);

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

    // Moving payments between the sandbox and production: only an admin with an email does it and that email hears of it,
    // a switch nobody is told about would be the quietest way to take the money of a site
    Response switch_payments(const Request &request)
    {
        auto admin = ansekai::site::admin_of(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json body = json::parse(request.body, nullptr, false);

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

        std::string environment = text(body, "environment");

        if (!ansekai::auth::is_json(request) || (environment != "sandbox" && environment != "production"))
        {
            return error_response(400, "invalid_environment");
        }

        if (admin->email.empty())
        {
            return error_response(409, "admin_email_required");
        }

        if (!(environment == "production" ? settings.production : settings.sandbox).configured)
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

        refresh_everyone(database);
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

        account.prices = parse_prices(given.prices);
        account.configured = !given.api_key.empty() && !account.webhook_secret.empty() && !account.prices.empty();

        return account;
    };

    settings.usage_every = std::chrono::seconds(config.billing_usage_seconds);
    settings.check_every = std::chrono::seconds(config.billing_check_seconds);
    settings.week = std::chrono::seconds(config.billing_week_seconds);
    settings.sandbox = read("sandbox", config.paddle_sandbox);
    settings.production = read("production", config.paddle_production);

    // Customers and subscriptions from before the environments belong to the one of the env file
    auto &database = ansekai::db::thread_connection();

    database.query("UPDATE billing_customers SET environment = $1 WHERE environment = ''", {config.paddle_environment});
    database.query("UPDATE billing_subscriptions SET environment = $1 WHERE environment = ''", {config.paddle_environment});
}

bool ansekai::billing::enabled()
{
    return account().configured && ansekai::site::settings()->payments_enabled;
}

void ansekai::billing::refresh_limits(Database &database, const std::string &user_id)
{
    database.query("UPDATE users SET spend_rules = $2::jsonb, account_revision = account_revision + 1 WHERE id = $1 AND spend_rules <> $2::jsonb",
                   {user_id, rules_for(database, user_id).dump()});
}

ansekai::billing::Gift ansekai::billing::give_plan(Database &database, const std::string &user_id, const std::string &plan, int months, const std::string &given_by)
{
    if (!ansekai::auth::choosable_plan(plan) || rank(plan) <= 0 || months < 1 || months > kMaxGiftMonths)
    {
        return Gift::Invalid;
    }

    std::vector<std::pair<std::string, std::string>> changed;

    {
        Transaction transaction(database);
        auto current = database.query("SELECT plan FROM users WHERE id::text = $1 FOR UPDATE", {user_id});

        if (current.empty())
        {
            return Gift::UnknownUser;
        }

        // A gift of a plan the account has already, apart from one that runs and gets longer, gives it nothing
        if (rank(plan) <= rank(*current.front()[0]) &&
            database.query("SELECT 1 FROM plan_gifts WHERE user_id::text = $1 AND plan = $2 AND ends_at > now()", {user_id, plan}).empty())
        {
            return Gift::NotAbove;
        }

        // A gift of the plan that runs goes on after it, another plan runs beside it and the better one counts
        database.query("INSERT INTO plan_gifts (user_id, plan, starts_at, ends_at, given_by) "
                       "SELECT $1::uuid, $2, s, s + make_interval(months => $3::int), NULLIF($4, '')::uuid "
                       "FROM (SELECT COALESCE(max(ends_at) FILTER (WHERE ends_at > now()), now()) AS s FROM plan_gifts WHERE user_id::text = $1 AND plan = $2) t",
                       {user_id, plan, std::to_string(months), given_by});

        if (auto settled = settle_account(database, user_id))
        {
            changed.emplace_back(user_id, *settled);
        }

        transaction.commit();
    }

    announce(database, changed);
    refresh_limits(database, user_id);

    return Gift::Done;
}

ansekai::billing::Cancel ansekai::billing::cancel_plan(Database &database, const std::string &user_id)
{
    auto current = database.query("SELECT plan FROM users WHERE id::text = $1", {user_id});

    if (current.empty())
    {
        return Cancel::UnknownUser;
    }

    const std::string &id = user_id;
    bool known = !database.query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 UNION ALL SELECT 1 FROM plan_gifts WHERE user_id = $1 LIMIT 1", {id}).empty();

    if (rank(*current.front()[0]) <= 0 && !running_subscription(database, id))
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
        else if (!known && rank(*database.query("SELECT plan FROM users WHERE id = $1 FOR UPDATE", {id}).front()[0]) > 0)
        {
            // A plan from before gifts, nothing else holds it
            database.query("UPDATE users SET plan = 'solo', account_revision = account_revision + 1 WHERE id = $1", {id});
            changed.emplace_back(id, "solo");
        }

        transaction.commit();
    }

    announce(database, changed);
    refresh_limits(database, id);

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
    router.add("POST", "/api/billing/topup", topup, RouteMode::Blocking);
    router.add("POST", "/api/billing/extra-regions", set_extra_regions, RouteMode::Blocking);
    router.add("POST", "/api/billing/stops", set_stops, RouteMode::Blocking);
    router.add("GET", "/api/billing/spend", spend, RouteMode::Blocking);
    router.add("POST", "/api/billing/paddle", webhook, RouteMode::Blocking);
    router.add("GET", "/api/admin/payments", admin_payments, RouteMode::Blocking);
    router.add("GET", "/api/admin/revenue", admin_revenue, RouteMode::Blocking);
    router.add("POST", "/api/billing/limit", set_account_limit, RouteMode::Blocking);
    router.add("POST", "/api/billing/game-limit", set_game_limit, RouteMode::Blocking);
    router.add("POST", "/api/admin/payments", switch_payments, RouteMode::Blocking);
}

/**
 * Keep the plans and the charges right while the server runs
 */
void ansekai::billing::run(std::stop_token stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    auto next_usage = std::chrono::steady_clock::now();
    auto next_check = std::chrono::steady_clock::now();

    bool synced = false;

    while (!wake.wait_for(lock, stop, kRunEvery, [] { return false; }))
    {
        // Payments that were turned on or off since the last start change the rules of every account
        if (!synced && ansekai::site::settings()->role == "main")
        {
            try
            {
                refresh_everyone(ansekai::db::thread_connection());
                synced = true;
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
        if (!enabled() || ansekai::site::settings()->role != "main")
        {
            continue;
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
}
