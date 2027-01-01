#include "ansekai/site/site.hpp"

#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/mail/mail.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <string_view>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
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

namespace
{
    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    Response waiting(const std::string &email)
    {
        return {.status = 202, .body = json{{"preRegistration", {{"email", email}, {"status", "pending"}}}}.dump()};
    }

    // Every request from the newest, the admin looks at one state at a time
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

        for (const Row &row : database.query("SELECT id, email, display_name, google_id IS NOT NULL, status, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                                             "to_char(decided_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM pre_registrations WHERE status = $1 "
                                             "ORDER BY created_at DESC LIMIT $2 OFFSET $3",
                                             {status, std::to_string(kPageSize + 1), std::to_string(page * kPageSize)}))
        {
            requests.push_back({{"id", *row[0]},
                                {"email", *row[1]},
                                {"displayName", *row[2]},
                                {"method", *row[3] == "t" ? "google" : "email"},
                                {"status", *row[4]},
                                {"createdAt", *row[5]},
                                {"decidedAt", row[6] ? json(*row[6]) : json(nullptr)}});
        }

        bool more = requests.size() > kPageSize;

        if (more)
        {
            requests.erase(requests.end() - 1);
        }

        json counts = {{"pending", 0}, {"approved", 0}, {"rejected", 0}};

        for (const Row &row : database.query("SELECT status, count(*) FROM pre_registrations GROUP BY status"))
        {
            counts[*row[0]] = std::stoi(*row[1]);
        }

        return {.body = json{{"requests", requests}, {"counts", counts}, {"more", more}}.dump()};
    }

    // Letting someone in makes its account with what it gave, turning it away keeps the request so it can't ask again
    Response decide(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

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
        auto rows = database.query("SELECT email, display_name, password_hash, google_id, status, COALESCE(came_from, '') FROM pre_registrations WHERE id = $1", {text_field(body, "id")});

        if (rows.empty())
        {
            return error_response(404, "request_not_found");
        }

        const auto &row = rows.front();

        if (decision == "reject")
        {
            // Someone who was let in already has an account, the admin holds or deletes that one instead
            if (*row[4] == "approved")
            {
                return error_response(409, "already_approved");
            }

            // The password stays, the admin can still change its mind and let it in later
            database.query("UPDATE pre_registrations SET status = 'rejected', decided_at = now() WHERE id = $1", {text_field(body, "id")});
            ansekai::mail::send(database, *row[0], ansekai::mail::templates::kPreRejected, {{"name", *row[1]}});

            return {.body = "{}"};
        }

        if (*row[4] == "approved")
        {
            return {.body = "{}"};
        }

        if (row[3])
        {
            ansekai::auth::User user;

            if (ansekai::auth::google_user(database, *row[3], *row[0], *row[1], user, *row[5]) == ansekai::auth::GoogleLogin::EmailTaken)
            {
                return error_response(409, "email_taken");
            }
        }
        else if (row[2])
        {
            try
            {
                database.query("INSERT INTO users (email, display_name, password_hash, came_from) VALUES ($1, $2, $3, NULLIF($4, ''))", {*row[0], *row[1], *row[2], *row[5]});
            }
            catch (const DatabaseError &error)
            {
                if (!error.unique_violation())
                {
                    throw;
                }

                return error_response(409, "email_taken");
            }
        }
        else
        {
            return error_response(409, "ask_again");
        }

        database.query("UPDATE pre_registrations SET status = 'approved', password_hash = NULL, decided_at = now() WHERE id = $1", {text_field(body, "id")});
        ansekai::mail::send(database, *row[0], ansekai::mail::templates::kPreApproved, {{"name", *row[1]}});

        return {.body = "{}"};
    }
} // namespace

/**
 * Leave a request instead of making an account
 */
Response ansekai::site::pre_register(Database &database, const std::string &email, const std::string &display_name, const std::string &password_hash, const std::string &came_from)
{
    if (!database.query("SELECT 1 FROM users WHERE email = $1", {email}).empty())
    {
        return error_response(409, "email_taken");
    }

    auto rows = database.query("SELECT status FROM pre_registrations WHERE email = $1", {email});

    if (!rows.empty() && *rows.front()[0] == "rejected")
    {
        return error_response(403, "pre_registration_rejected");
    }

    // Asking again while it waits only takes the newer name and password, an account that was deleted after approval may ask again. The first link counts
    database.query("INSERT INTO pre_registrations (email, display_name, password_hash, came_from) VALUES ($1, $2, $3, NULLIF($4, '')) "
                   "ON CONFLICT (email) DO UPDATE SET display_name = $2, password_hash = $3, status = 'pending', created_at = now(), decided_at = NULL, "
                   "came_from = COALESCE(pre_registrations.came_from, EXCLUDED.came_from)",
                   {email, display_name, password_hash, ansekai::auth::clean_label(came_from)});
    ansekai::mail::send(database, email, ansekai::mail::templates::kPreRegistered, {{"name", display_name}});

    return waiting(email);
}

/**
 * Leave a request for someone who came with Google
 */
std::string ansekai::site::pre_register_google(Database &database, const std::string &google_id, const std::string &email, const std::string &display_name, const std::string &came_from)
{
    auto rows = database.query("SELECT status FROM pre_registrations WHERE email = $1 OR google_id = $2", {email, google_id});

    if (!rows.empty() && *rows.front()[0] == "rejected")
    {
        return "rejected";
    }

    database.query("INSERT INTO pre_registrations (email, display_name, google_id, came_from) VALUES ($1, $2, $3, NULLIF($4, '')) "
                   "ON CONFLICT (email) DO UPDATE SET display_name = $2, google_id = $3, status = 'pending', decided_at = NULL, "
                   "came_from = COALESCE(pre_registrations.came_from, EXCLUDED.came_from)",
                   {email, display_name, google_id, ansekai::auth::clean_label(came_from)});
    ansekai::mail::send(database, email, ansekai::mail::templates::kPreRegistered, {{"name", display_name}});

    return "pending";
}

/**
 * Did the admin turn an email away
 */
bool ansekai::site::turned_away(Database &database, const std::string &email, const std::string &google_id)
{
    return !database.query("SELECT 1 FROM pre_registrations WHERE status = 'rejected' AND (email = $1 OR (google_id = $2 AND $2 <> ''))", {email, google_id}).empty();
}

/**
 * Nobody has to decide about a request any more
 */
void ansekai::site::close_request(Database &database, const std::string &email)
{
    database.query("UPDATE pre_registrations SET status = 'approved', password_hash = NULL, decided_at = now() WHERE email = $1 AND status = 'pending'", {email});
}

/**
 * Where a request stands
 */
std::string ansekai::site::pre_registration_state(Database &database, const std::string &email, const std::string &password)
{
    auto rows = database.query("SELECT status, password_hash FROM pre_registrations WHERE email = $1 AND status <> 'approved'", {email});

    if (rows.empty())
    {
        return "";
    }

    // Only the one who asked learns about it, a wrong password learns nothing
    if (!rows.front()[1] || !ansekai::auth::verify_password(password, *rows.front()[1]))
    {
        return "";
    }

    return *rows.front()[0];
}

/**
 * Add the routes of the pre-registrations
 */
void ansekai::site::add_pre_registration_routes(Router &router)
{
    router.add("GET", "/api/admin/pre-registrations", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/pre-registrations/decide", [](const Request &request) { return decide(request); }, RouteMode::Blocking);
}
