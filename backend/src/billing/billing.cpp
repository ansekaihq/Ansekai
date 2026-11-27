#include "ansekai/billing/billing.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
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
constexpr int64_t kMinimumCents = 100; // Less waits for the next month, a charge of a few cents costs more than it brings
constexpr int kMaxChargeAttempts = 6;
constexpr std::chrono::minutes kOffersFor(10); // Prices and trials are read from Paddle, a change there shows on the site after this
constexpr std::chrono::seconds kRunEvery(5);
constexpr std::array<std::string_view, 12> kMonthNames = {"January", "February", "March", "April", "May", "June",
                                                          "July", "August", "September", "October", "November", "December"};

// Subscriptions in these states keep their plan, a payment that failed gets the days Paddle gives it to try again
#define ANSEKAI_RUNNING "('active', 'trialing', 'past_due')"
#define ANSEKAI_SUBSCRIPTION_COLUMNS "id, status, plan, billing_interval, to_char(period_ends_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
                                     "to_char(cancel_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
                                     "CASE WHEN paid_until > now() THEN paid_plan END, to_char(paid_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

namespace
{
    struct Price
    {
        std::string plan;
        std::string interval; // month or year
        std::string id;
    };

    struct Settings
    {
        std::string environment;
        std::string client_token;
        std::string webhook_secret;
        std::string usage_product;
        std::chrono::seconds usage_every{600};
        std::vector<Price> prices;
        bool configured = false;
    };

    Settings settings;

    // What Paddle sells each price for now: its amount, currency and free trial, read from Paddle so the site never tells another price
    std::mutex offers_mutex;
    json offers = nullptr;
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
        auto found = std::ranges::find_if(settings.prices, [&](const Price &price) { return price.plan == plan && price.interval == interval; });

        return found == settings.prices.end() ? nullptr : &*found;
    }

    const Price *price_by_id(const std::string &id)
    {
        auto found = std::ranges::find(settings.prices, id, &Price::id);

        return found == settings.prices.end() ? nullptr : &*found;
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
        auto rows = database.query("SELECT " ANSEKAI_SUBSCRIPTION_COLUMNS " FROM billing_subscriptions WHERE user_id = $1 AND status IN " ANSEKAI_RUNNING
                                   " ORDER BY updated_at DESC LIMIT 1",
                                   {user_id});

        if (rows.empty())
        {
            return std::nullopt;
        }

        const auto &row = rows.front();

        return Subscription{*row[0], *row[1], *row[2], *row[3], value_or_empty(row[4]), value_or_empty(row[5]), value_or_empty(row[6]), value_or_empty(row[7])};
    }

    json subscription_json(const Subscription &subscription)
    {
        auto or_null = [](const std::string &text) { return text.empty() ? json(nullptr) : json(text); };

        return {{"id", subscription.id},
                {"status", subscription.status},
                {"plan", subscription.plan},
                {"interval", subscription.interval},
                {"periodEndsAt", or_null(subscription.period_ends_at)},
                {"cancelAt", or_null(subscription.cancel_at)},
                {"paidPlan", or_null(subscription.paid_plan)},
                {"paidUntil", subscription.paid_plan.empty() ? json(nullptr) : or_null(subscription.paid_until)}};
    }

    // The plan the subscriptions of an account give it: the best one that runs, a dearer plan still paid for counts,
    // none that runs means the free plan. An account that never had a subscription keeps what the admin gave it
    std::optional<std::string> settle_account(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT plan, status, CASE WHEN paid_until > now() THEN paid_plan END FROM billing_subscriptions WHERE user_id = $1", {user_id});

        if (rows.empty())
        {
            return std::nullopt;
        }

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
            database.query("INSERT INTO billing_customers (user_id, customer_id) VALUES ($1, $2) ON CONFLICT DO NOTHING", {user_id, customer});
        }

        const json period = subscription.value("current_billing_period", json(nullptr));
        const json scheduled = subscription.value("scheduled_change", json(nullptr));
        std::string cancel_at = text(scheduled, "action") == "cancel" ? text(scheduled, "effective_at") : "";

        auto stored = database.query("INSERT INTO billing_subscriptions (id, user_id, customer_id, status, plan, billing_interval, period_ends_at, cancel_at, updated_at) "
                                     "VALUES ($1, $2, $3, $4, $5, $6, $7::timestamptz, $8::timestamptz, $9::timestamptz) "
                                     "ON CONFLICT (id) DO UPDATE SET status = EXCLUDED.status, plan = EXCLUDED.plan, billing_interval = EXCLUDED.billing_interval, "
                                     "period_ends_at = EXCLUDED.period_ends_at, cancel_at = EXCLUDED.cancel_at, updated_at = EXCLUDED.updated_at "
                                     "WHERE billing_subscriptions.updated_at <= EXCLUDED.updated_at RETURNING user_id",
                                     {id, user_id, customer, status, price->plan, price->interval, nullable(text(period, "ends_at")), nullable(cancel_at), updated});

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
    void take_answer(Database &database, const json &subscription)
    {
        std::vector<std::pair<std::string, std::string>> changed;

        {
            Transaction transaction(database);

            if (auto user = store_subscription(database, subscription))
            {
                if (auto plan = settle_account(database, *user))
                {
                    changed.emplace_back(*user, *plan);
                }
            }

            transaction.commit();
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
        auto known = database.query("SELECT customer_id FROM billing_customers WHERE user_id = $1", {user.id});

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

        database.query("INSERT INTO billing_customers (user_id, customer_id) VALUES ($1, $2) ON CONFLICT (user_id) DO NOTHING", {user.id, customer});

        return *database.query("SELECT customer_id FROM billing_customers WHERE user_id = $1", {user.id}).front()[0];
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

        return Choice{*user, price};
    }

    // The prices of Paddle, read again after a while; the last ones stay while Paddle can't be reached
    json current_offers()
    {
        std::scoped_lock lock(offers_mutex);

        if (!offers.is_null() && std::chrono::steady_clock::now() < offers_until)
        {
            return offers;
        }

        json read = json::object();

        for (const auto &price : settings.prices)
        {
            auto answer = paddle::call("GET", "/prices/" + price.id);

            if (answer.status != 200)
            {
                offers_until = std::chrono::steady_clock::now() + std::chrono::minutes(1);
                return offers;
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
        offers_until = std::chrono::steady_clock::now() + kOffersFor;

        return offers;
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
            return {.body = json{{"enabled", false}}.dump()};
        }

        auto &database = ansekai::db::thread_connection();
        auto subscription = running_subscription(database, user->id);
        json intervals = json::object();
        json charges = json::array();

        for (const auto &price : settings.prices)
        {
            intervals[price.plan].push_back(price.interval);
        }

        for (const auto &row : database.query("SELECT to_char(month, 'YYYY-MM'), cents, status FROM usage_charges WHERE user_id = $1 ORDER BY month DESC LIMIT 12", {user->id}))
        {
            charges.push_back({{"month", *row[0]}, {"cents", std::stoll(*row[1])}, {"status", *row[2]}});
        }

        return {.body = json{{"enabled", true},
                             {"environment", settings.environment},
                             {"clientToken", settings.client_token},
                             {"intervals", intervals},
                             {"offers", current_offers()},
                             {"subscription", subscription ? subscription_json(*subscription) : json(nullptr)},
                             {"charges", charges}}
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

        return {.body = json{{"customerId", *customer}, {"priceId", price->id}, {"userId", user.id}}.dump()};
    }

    // Another plan or interval on a running subscription
    // Up is charged at once for the rest of the period, down and the same plan take effect at the renewal: the plan paid for stays until then
    Response change(const Request &request)
    {
        auto choice = read_choice(request);

        if (auto *refused = std::get_if<Response>(&choice))
        {
            return *refused;
        }

        auto &[user, price] = std::get<Choice>(choice);
        auto &database = ansekai::db::thread_connection();
        auto subscription = running_subscription(database, user.id);

        if (!subscription)
        {
            return error_response(409, "not_subscribed");
        }

        if (subscription->status == "past_due")
        {
            return error_response(409, "payment_overdue");
        }

        if (!subscription->cancel_at.empty())
        {
            return error_response(409, "cancel_scheduled");
        }

        if (subscription->plan == price->plan && subscription->interval == price->interval)
        {
            return {.body = json{{"subscription", subscription_json(*subscription)}}.dump()};
        }

        std::string held = subscription->paid_plan.empty() ? subscription->plan : subscription->paid_plan;
        bool back = !subscription->paid_plan.empty() && price->plan == subscription->paid_plan;
        bool up = !back && rank(price->plan) > rank(held);
        bool down = !back && rank(price->plan) < rank(held);

        // Down keeps the plan paid for until the period ends, it is written before Paddle hears of it so its event can't drop the plan early
        if (down && subscription->paid_plan.empty())
        {
            database.query("UPDATE billing_subscriptions SET paid_plan = $1, paid_until = period_ends_at WHERE id = $2", {held, subscription->id});
        }

        json body = {{"items", json::array({{{"price_id", price->id}, {"quantity", 1}}})}, {"proration_billing_mode", up ? "prorated_immediately" : "do_not_bill"}};

        if (up)
        {
            body["on_payment_failure"] = "prevent_change";
        }

        auto changed = paddle::call("PATCH", "/subscriptions/" + subscription->id, body);

        if (changed.status != 200)
        {
            if (down && subscription->paid_plan.empty())
            {
                database.query("UPDATE billing_subscriptions SET paid_plan = NULL, paid_until = NULL WHERE id = $1", {subscription->id});
            }

            return changed.status == 400 || changed.status == 402 ? Response{.status = 402, .body = json{{"error", "payment_failed"}, {"message", paddle::problem(changed)}}.dump()}
                                                                  : paddle_failed(changed);
        }

        // Up or back to the plan paid for: nothing is held anymore
        if (up || back)
        {
            database.query("UPDATE billing_subscriptions SET paid_plan = NULL, paid_until = NULL WHERE id = $1", {subscription->id});
        }

        take_answer(database, changed.body);

        return {.body = json{{"subscription", subscription_json(*running_subscription(database, user.id))}}.dump()};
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
        auto customer = database.query("SELECT customer_id FROM billing_customers WHERE user_id = $1", {user->id});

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

    // Paddle tells what happened: signed with the secret of the destination, each event taken once and with its changes in one transaction,
    // so an event that fails here is sent again and nothing of it stays half done
    Response webhook(const Request &request)
    {
        if (!ansekai::billing::enabled())
        {
            return error_response(404, "not_found");
        }

        auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

        if (!paddle::signed_by_paddle(request.header("Paddle-Signature"), request.body, settings.webhook_secret, now))
        {
            return error_response(401, "invalid_signature");
        }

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

        {
            Transaction transaction(database);
            bool fresh = !database.query("INSERT INTO billing_events (id, type, occurred_at) VALUES ($1, $2, $3::timestamptz) ON CONFLICT (id) DO NOTHING RETURNING id",
                                         {id, type, occurred})
                              .empty();

            if (fresh && type.starts_with("subscription."))
            {
                if (auto user = store_subscription(database, event["data"]))
                {
                    if (auto plan = settle_account(database, *user))
                    {
                        changed.emplace_back(*user, *plan);
                    }
                }
            }

            transaction.commit();
        }

        announce(database, changed);

        return {.body = "{}"};
    }

    // The use above the plan of the month that ended, charged on the subscription at once
    // A month too small to charge goes into the next one, a subscription behind on its payment waits until it is paid
    void charge_usage(Database &database)
    {
        std::string month = *database.query("SELECT to_char(date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month', 'YYYY-MM')").front()[0];
        std::string first_day = month + "-01";

        for (const auto &row : database.query("SELECT DISTINCT s.user_id, u.plan FROM billing_subscriptions s JOIN users u ON u.id = s.user_id "
                                              "WHERE (s.status <> 'canceled' OR s.updated_at >= $1::date) "
                                              "AND NOT EXISTS (SELECT 1 FROM usage_charges c WHERE c.user_id = s.user_id AND c.month = $1::date)",
                                              {first_day}))
        {
            const std::string &user_id = *row[0];
            auto plan = ansekai::auth::find_plan(*row[1]);
            double dollars = ansekai::usage::month_dollars(database, user_id, month, plan ? plan->included_runs : 0);
            Transaction transaction(database);
            int64_t cents = std::llround(dollars * 100.0);

            for (const auto &carried : database.query("UPDATE usage_charges SET status = 'moved', updated_at = now() WHERE user_id = $1 AND status = 'carried' RETURNING cents", {user_id}))
            {
                cents += std::stoll(*carried[0]);
            }

            database.query("INSERT INTO usage_charges (user_id, month, plan, cents, status) VALUES ($1, $2::date, $3, $4, $5) ON CONFLICT DO NOTHING",
                           {user_id, first_day, *row[1], std::to_string(cents), cents < kMinimumCents ? "carried" : "waiting"});
            transaction.commit();
        }

        for (const auto &row : database.query("SELECT user_id, to_char(month, 'YYYY-MM'), cents, attempts FROM usage_charges "
                                              "WHERE status IN ('waiting', 'failed') AND attempts < $1 AND updated_at <= now() - interval '1 hour' * attempts",
                                              {std::to_string(kMaxChargeAttempts)}))
        {
            const std::string &user_id = *row[0];
            std::string charged_month = *row[1];
            auto subscription = running_subscription(database, user_id);

            if (!subscription)
            {
                database.query("UPDATE usage_charges SET status = 'uncollectible', detail = 'no subscription runs', updated_at = now() WHERE user_id = $1 AND month = $2::date",
                               {user_id, charged_month + "-01"});
                continue;
            }

            // Paddle takes no charge on a subscription behind on its payment, it waits for the card to work again
            if (subscription->status == "past_due")
            {
                continue;
            }

            if (settings.usage_product.empty())
            {
                database.query("UPDATE usage_charges SET status = 'failed', attempts = $3, detail = 'ANSEKAI_PADDLE_USAGE_PRODUCT is not set', updated_at = now() "
                               "WHERE user_id = $1 AND month = $2::date",
                               {user_id, charged_month + "-01", std::to_string(kMaxChargeAttempts)});
                continue;
            }

            int month_number = std::stoi(charged_month.substr(5, 2));
            std::string description = "Use above the " + plan_name(subscription->plan) + " plan in " + std::string(kMonthNames[month_number - 1]) + " " + charged_month.substr(0, 4);
            json item = {{"quantity", 1},
                         {"price", {{"description", description},
                                    {"name", "Usage"},
                                    {"product_id", settings.usage_product},
                                    {"tax_mode", "account_setting"},
                                    {"unit_price", {{"amount", *row[2]}, {"currency_code", "USD"}}}}}};
            auto answer = paddle::call("POST", "/subscriptions/" + subscription->id + "/charge", {{"effective_from", "immediately"}, {"items", json::array({item})}});
            bool done = answer.status == 200 || answer.status == 201;

            database.query("UPDATE usage_charges SET status = $3, attempts = attempts + 1, subscription_id = $4, detail = $5, updated_at = now() WHERE user_id = $1 AND month = $2::date",
                           {user_id, charged_month + "-01", done ? "charged" : "failed", subscription->id, done ? "" : paddle::problem(answer)});
        }
    }

    void run_once(Database &database, std::chrono::steady_clock::time_point &next_usage)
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
        }
    }
} // namespace

/**
 * Read the settings of Paddle
 */
void ansekai::billing::configure(const core::Config &config)
{
    paddle::configure(config);

    settings.environment = config.paddle_environment;
    settings.client_token = config.paddle_client_token;
    settings.webhook_secret = config.paddle_webhook_secret;
    settings.usage_product = config.paddle_usage_product;
    settings.usage_every = std::chrono::seconds(config.billing_usage_seconds);
    settings.prices = parse_prices(config.paddle_prices);
    settings.configured = !config.paddle_api_key.empty() && !config.paddle_webhook_secret.empty() && !settings.prices.empty();
}

bool ansekai::billing::enabled()
{
    return settings.configured;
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
    router.add("POST", "/api/billing/checkout", checkout, RouteMode::Blocking);
    router.add("POST", "/api/billing/change", change, RouteMode::Blocking);
    router.add("POST", "/api/billing/cancel", [](const Request &request) { return cancel(request, true); }, RouteMode::Blocking);
    router.add("POST", "/api/billing/resume", [](const Request &request) { return cancel(request, false); }, RouteMode::Blocking);
    router.add("POST", "/api/billing/portal", portal, RouteMode::Blocking);
    router.add("POST", "/api/billing/paddle", webhook, RouteMode::Blocking);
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

    while (!wake.wait_for(lock, stop, kRunEvery, [] { return false; }))
    {
        // A node keeps no accounts of its own, the main bills them all
        if (!enabled() || ansekai::site::settings()->role != "main")
        {
            continue;
        }

        try
        {
            run_once(ansekai::db::thread_connection(), next_usage);
        }
        catch (const std::exception &error)
        {
            std::cerr << "billing failed: " << error.what() << std::endl;
        }
    }
}
