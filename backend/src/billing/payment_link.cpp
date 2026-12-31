#include "ansekai/billing/payment_link.hpp"

#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/limits/limits.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <semaphore>
#include <string>
#include <string_view>

/**
 * Usings
 */
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::limits::Scope;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::string_view kTransaction = "txn_"; // And 26 letters and digits
constexpr std::size_t kIdSize = 26;
constexpr std::chrono::seconds kKnownFor(30);     // Opening a link again asks Paddle once
constexpr int kOfOne = 10;                        // Links that somebody opens in a minute
constexpr int kOfAll = 30;                        // And all strangers together: Paddle counts the calls of this server, the charges of every account are among them
constexpr int kOfLate = 30;                       // Once those are gone there are as many again, one for each line: whoever opens a single link still sees it
constexpr int kAsking = 2;                        // At once. They have places of their own, strangers never take the one of somebody who buys

namespace
{
    // What Paddle said about a transaction
    struct Known
    {
        std::string state; // open, paid or canceled, empty when there is nothing to pay here
        std::string user_id;
        std::string account; // o•••@example.com
        Clock::time_point until;
    };

    std::mutex mutex;
    std::map<std::string, Known> known;
    std::counting_semaphore<kAsking> places(kAsking);

    bool is_transaction(std::string_view id)
    {
        return id.size() == kTransaction.size() + kIdSize && id.starts_with(kTransaction) &&
               std::ranges::all_of(id.substr(kTransaction.size()), [](char letter) { return (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'z'); });
    }

    std::string text(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<Known> remembered(const std::string &id)
    {
        std::scoped_lock lock(mutex);

        std::erase_if(known, [now = Clock::now()](const auto &entry) { return entry.second.until <= now; });

        auto found = known.find(id);

        return found == known.end() ? std::nullopt : std::optional(found->second);
    }

    // Has somebody a subscription here, also one that is behind on its payment: those are the ones the mails with a link go to
    bool subscribes(const std::string &user_id)
    {
        return !ansekai::db::thread_connection().query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 LIMIT 1", {user_id}).empty();
    }

    // Counts a look at Paddle. Who is signed in and subscribes has a count of his own, no stranger uses it up. The others share one, the ones of one address
    // first: somebody with one address uses up only its own, and somebody with a few keeps nobody else away
    bool may_ask(std::string_view address, const std::optional<ansekai::auth::User> &user)
    {
        static ansekai::limits::Limiter limiter;
        auto passes = [&](const std::string &count, Scope scope, int most, std::string_view who)
        { return limiter.check("payment link " + count, {.rules = {{scope, 60, most, 0}}, .allow = {}, .block = {}}, who).status == 0; };

        if (user && subscribes(user->id))
        {
            return passes("of " + user->id, Scope::AnyIp, kOfOne, address);
        }

        std::string line = ansekai::limits::line_of(address);

        return passes("of one", Scope::SameIp, kOfOne, address) &&
               (passes("of all", Scope::AnyIp, kOfAll, address) || (passes("of a line", Scope::SameIp, 1, line) && passes("of late ones", Scope::AnyIp, kOfLate, address)));
    }

    // The account a transaction is for, by its customer. The data that travels with a transaction may come from the browser that made it, it proves nothing
    void whose(Known &one, const std::string &customer, const std::string &environment)
    {
        auto rows = ansekai::db::thread_connection().query("SELECT u.id, COALESCE(u.email, '') FROM billing_customers c JOIN users u ON u.id = c.user_id WHERE c.customer_id = $1 AND c.environment = $2",
                                                           {customer, environment});

        if (!rows.empty())
        {
            one.user_id = *rows.front()[0];
            one.account = ansekai::auth::masked_email(*rows.front()[1]);
        }
    }

    // A transaction as Paddle has it now
    Known read(const json &transaction, const std::string &environment)
    {
        std::string status = text(transaction, "status");
        Known one{.state = status == "paid" || status == "completed" ? "paid" : status == "canceled" ? "canceled" : "open", .user_id = "", .account = "", .until = {}};

        whose(one, text(transaction, "customer_id"), environment);

        // Made by a browser and for no account of ours: anybody who reads the token of the checkout can make one and send its link around. The checkout of
        // this site always has a customer the server made
        if (one.user_id.empty() && text(transaction, "origin") == "web")
        {
            one.state.clear();
        }

        return one;
    }

    Response no_link()
    {
        return error_response(404, "link_not_found");
    }
} // namespace

/**
 * What the page of a payment link may know
 */
Response ansekai::billing::payment_link::look(const Request &request, const std::string &environment, const std::string &client_token)
{
    std::string id = request.query_value("id");

    if (!is_transaction(id))
    {
        return no_link();
    }

    std::string key = environment + " " + id;
    auto one = remembered(key);
    auto user = ansekai::auth::request_user(request);

    if (!one)
    {
        if (!may_ask(request.peer, user))
        {
            return {.status = 429, .body = json{{"error", "too_many_links"}, {"retryAfter", 60}}.dump(), .headers = {{"Retry-After", "60"}}};
        }

        if (!places.try_acquire())
        {
            return paddle::busy();
        }

        paddle::Answer answer;

        {
            // Free again when the call ends in an exception too
            struct Free
            {
                ~Free()
                {
                    places.release();
                }
            } free;

            answer = paddle::call_in(environment, "GET", "/transactions/" + id);
        }

        if (answer.status == 200 && text(answer.body, "id") == id)
        {
            one = read(answer.body, environment);
        }
        else if (answer.status == 404 || answer.status == 400)
        {
            one.emplace();
        }
        else
        {
            // Its words are for the log: they may tell about the key of this server
            return error_response(502, "paddle_error");
        }

        one->until = Clock::now() + kKnownFor;

        std::scoped_lock lock(mutex);

        known.insert_or_assign(key, *one);
    }

    if (one->state.empty())
    {
        return no_link();
    }

    return {.body = json{{"environment", environment},
                         {"clientToken", client_token},
                         {"state", one->state},
                         {"account", one->account.empty() ? json(nullptr) : json(one->account)},
                         {"yours", user && !one->user_id.empty() && user->id == one->user_id}}
                        .dump(),
            .headers = {{"Cache-Control", "no-store"}}};
}
