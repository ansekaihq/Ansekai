#include "ansekai/site/site.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/mail/mail.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <string_view>

/**
 * Usings
 */
using ansekai::db::Row;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kPageSize = 50;
constexpr std::size_t kNameMax = 120;
constexpr std::size_t kPurposeMax = 500;
constexpr std::size_t kMessageMax = 2000;

namespace
{
    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::string trimmed(std::string text)
    {
        auto blank = [](unsigned char letter) { return std::isspace(letter) != 0; };

        while (!text.empty() && blank(text.back()))
        {
            text.pop_back();
        }

        std::size_t first = 0;

        while (first < text.size() && blank(text[first]))
        {
            first++;
        }

        return text.substr(first);
    }

    bool is_uuid(std::string_view text)
    {
        if (text.size() != 36)
        {
            return false;
        }

        for (std::size_t index = 0; index < text.size(); index++)
        {
            bool dash = index == 8 || index == 13 || index == 18 || index == 23;

            if (dash ? text[index] != '-' : !std::isxdigit(static_cast<unsigned char>(text[index])))
            {
                return false;
            }
        }

        return true;
    }

    // A plan someone can ask for: one an account could buy, the free plan needs no asking
    // Only a plan above the one the account has: a request for the same or a cheaper one would only give the admin work, or take a plan away
    bool askable(const std::string &plan, const std::string &current)
    {
        auto wanted = ansekai::auth::find_plan(plan);
        auto now = ansekai::auth::find_plan(current);

        return ansekai::auth::choosable_plan(plan) && plan != "solo" && current != ansekai::auth::kUnlimited && wanted &&
               (!now || wanted->dollars > now->dollars);
    }

    // The name of a plan in a mail: studio is Studio
    std::string plan_name(std::string id)
    {
        if (!id.empty())
        {
            id[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(id[0])));
        }

        return id;
    }

    // A request from its columns, starting at the column it begins in
    json request_json(const Row &row, std::size_t at = 0)
    {
        return {{"id", *row[at]},
                {"kind", *row[at + 1]},
                {"name", *row[at + 2]},
                {"company", *row[at + 3]},
                {"plan", *row[at + 4]},
                {"purpose", *row[at + 5]},
                {"message", *row[at + 6]},
                {"status", *row[at + 7]},
                {"createdAt", *row[at + 8]},
                {"decidedAt", row[at + 9] ? json(*row[at + 9]) : json(nullptr)}};
    }

#define ANSEKAI_REQUEST_ROW                                                                                                                                    \
    "r.id, r.kind, r.name, r.company, r.plan, r.purpose, r.message, r.status, to_char(r.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
    "to_char(r.decided_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

    // Whether the form is open and the latest request of the account, the plan pages show the button and where the request stands
    Response mine(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT " ANSEKAI_REQUEST_ROW " FROM plan_requests r WHERE r.user_id::text = $1 ORDER BY r.created_at DESC LIMIT 1", {user->id});

        return {.body = json{{"open", ansekai::site::settings()->plan_requests}, {"request", rows.empty() ? json(nullptr) : request_json(rows.front())}}.dump()};
    }

    // An account asks for a plan: the email comes from the account, asking again while it waits changes the request
    Response ask(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::site::settings()->plan_requests)
        {
            return error_response(403, "plan_requests_closed");
        }

        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string kind = text_field(body, "kind");
        std::string name = trimmed(text_field(body, "name"));
        std::string company = kind == "company" ? trimmed(text_field(body, "company")) : "";
        std::string plan = text_field(body, "plan");
        std::string purpose = trimmed(text_field(body, "purpose"));
        std::string message = trimmed(text_field(body, "message"));

        if (kind != "individual" && kind != "company")
        {
            return error_response(400, "invalid_kind");
        }

        if (name.empty() || name.size() > kNameMax || (kind == "company" && (company.empty() || company.size() > kNameMax)))
        {
            return error_response(400, "invalid_name");
        }

        if (!askable(plan, user->plan))
        {
            return error_response(400, "invalid_plan");
        }

        if (purpose.empty() || purpose.size() > kPurposeMax || message.size() > kMessageMax)
        {
            return error_response(400, "invalid_text");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("INSERT INTO plan_requests AS r (user_id, kind, name, company, plan, purpose, message) VALUES ($1::uuid, $2, $3, $4, $5, $6, $7) "
                                   "ON CONFLICT (user_id) WHERE status = 'pending' DO UPDATE SET kind = $2, name = $3, company = $4, plan = $5, purpose = $6, message = $7 "
                                   "RETURNING (xmax = 0), " ANSEKAI_REQUEST_ROW,
                                   {user->id, kind, name, company, plan, purpose, message});
        // Only a new request tells the admins, a change of one that waits would fill their mail
        bool fresh = *rows.front()[0] == "t";
        if (fresh)
        {
            // The name and the company are words of whoever asks, they stay on the page of the admin side: a mail of the site only says its own
            for (const Row &admin : database.query("SELECT id FROM users WHERE is_admin AND email IS NOT NULL"))
            {
                ansekai::mail::send_to_user(database, *admin[0], ansekai::mail::templates::kPlanRequested, {{"account", user->email}, {"kind", kind}, {"plan", plan_name(plan)}});
            }
        }

        return {.status = fresh ? 201 : 200, .body = json{{"open", true}, {"request", request_json(rows.front(), 1)}}.dump()};
    }

    // Every request from the newest with the email of its account, the admin looks at one state at a time
    Response list(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        std::string status = request.query_value("status");
        int page = std::max(0, std::atoi(request.query_value("page").c_str()));

        if (status != "pending" && status != "approved" && status != "rejected")
        {
            status = "pending";
        }

        auto &database = ansekai::db::thread_connection();
        json requests = json::array();

        for (const Row &row : database.query("SELECT " ANSEKAI_REQUEST_ROW ", COALESCE(u.email, ''), u.plan, u.id FROM plan_requests r JOIN users u ON u.id = r.user_id "
                                             "WHERE r.status = $1 ORDER BY r.created_at DESC LIMIT $2 OFFSET $3",
                                             {status, std::to_string(kPageSize + 1), std::to_string(page * kPageSize)}))
        {
            json item = request_json(row);

            item["email"] = *row[10];
            item["currentPlan"] = *row[11];
            item["userId"] = *row[12];
            requests.push_back(item);
        }

        bool more = requests.size() > kPageSize;

        if (more)
        {
            requests.erase(requests.end() - 1);
        }

        json counts = {{"pending", 0}, {"approved", 0}, {"rejected", 0}};

        for (const Row &row : database.query("SELECT status, count(*) FROM plan_requests GROUP BY status"))
        {
            counts[*row[0]] = std::stoi(*row[1]);
        }

        return {.body = json{{"requests", requests}, {"counts", counts}, {"more", more}}.dump()};
    }

    // Approving gives the plan as a gift for the months the admin picks, the account hears of it like any change of plan; rejecting tells it too
    Response decide(const Request &request)
    {
        auto admin = ansekai::site::admin_of(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !is_uuid(text_field(body, "id")))
        {
            return error_response(400, "invalid_request");
        }

        std::string decision = text_field(body, "decision");

        if (decision != "approve" && decision != "reject")
        {
            return error_response(400, "invalid_decision");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT user_id, plan, status FROM plan_requests WHERE id = $1", {text_field(body, "id")});

        if (rows.empty())
        {
            return error_response(404, "request_not_found");
        }

        const auto &row = rows.front();

        if (*row[2] != "pending")
        {
            return error_response(409, "already_decided");
        }

        if (decision == "reject")
        {
            database.query("UPDATE plan_requests SET status = 'rejected', decided_at = now() WHERE id = $1", {text_field(body, "id")});
            ansekai::mail::send_to_user(database, *row[0], ansekai::mail::templates::kPlanRequestRejected, {{"plan", plan_name(*row[1])}});

            return {.body = "{}"};
        }

        // The admin may give another plan than the one asked for
        std::string plan = text_field(body, "plan").empty() ? *row[1] : text_field(body, "plan");
        auto months = body.contains("months") && body["months"].is_number_integer() ? body["months"].get<long long>() : 0;

        // give_plan refuses a plan that isn't above the one the account has now
        if (!askable(plan, "") || months < 1 || months > ansekai::billing::kMaxGiftMonths)
        {
            return error_response(400, "invalid_gift");
        }

        auto result = ansekai::billing::give_plan(database, *row[0], plan, static_cast<int>(months), admin->id);

        if (result != ansekai::billing::Gift::Done)
        {
            return error_response(result == ansekai::billing::Gift::NotAbove ? 409 : 400, result == ansekai::billing::Gift::NotAbove ? "not_above" : "invalid_gift");
        }

        database.query("UPDATE plan_requests SET status = 'approved', plan = $2, decided_at = now() WHERE id = $1", {text_field(body, "id"), plan});

        return {.body = "{}"};
    }
} // namespace

/**
 * Add the routes of the plan requests
 */
void ansekai::site::add_plan_request_routes(Router &router)
{
    router.add("GET", "/api/plan-requests", [](const Request &request) { return mine(request); }, RouteMode::Blocking);
    router.add("POST", "/api/plan-requests", [](const Request &request) { return ask(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/plan-requests", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/plan-requests/decide", [](const Request &request) { return decide(request); }, RouteMode::Blocking);
}
