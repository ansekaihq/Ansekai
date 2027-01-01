#include "ansekai/site/site.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/players/stopped.hpp"

#include <nlohmann/json.hpp>

#include <string_view>

/**
 * Usings
 */
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kUsersPerPage = 50;
constexpr int kMaxHoldDays = 3650;
constexpr int kLabelsShown = 20;
constexpr std::size_t kMaxReason = 300;

#define ANSEKAI_ISO(column) "to_char(" column " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

// Columns of a row of the list, the counts leave deleted games apart
#define ANSEKAI_USER_ROW                                                                                                                   \
    "u.id, COALESCE(u.email, ''), u.display_name, COALESCE(u.username, ''), u.plan, u.is_admin, " ANSEKAI_ISO("u.created_at") ", "       \
    "CASE WHEN u.status <> 'active' AND (u.status_until IS NULL OR u.status_until > now()) THEN u.status ELSE 'active' END, "            \
    "COALESCE(" ANSEKAI_ISO("u.status_until") ", ''), u.status_reason, "                                                                \
    "(SELECT count(*) FROM games g WHERE g.owner_id = u.id AND g.deleted_at IS NULL), "                                                \
    "(SELECT count(*) FROM games g WHERE g.owner_id = u.id AND g.deleted_at IS NOT NULL), "                                            \
    "COALESCE((SELECT x.plan || ' ' || " ANSEKAI_ISO("x.ends_at") " FROM plan_gifts x WHERE x.user_id = u.id AND x.starts_at <= now() AND x.ends_at > now() "     \
    "ORDER BY x.ends_at DESC LIMIT 1), ''), COALESCE(u.came_from, '')"

namespace
{
    json user_row(const ansekai::db::Row &row)
    {
        return {{"id", *row[0]},
                {"email", *row[1]},
                {"displayName", *row[2]},
                {"username", *row[3]},
                {"plan", *row[4]},
                {"isAdmin", *row[5] == "t"},
                {"createdAt", *row[6]},
                {"status", *row[7]},
                {"statusUntil", row[8]->empty() || *row[7] == "active" ? json(nullptr) : json(*row[8])},
                {"statusReason", *row[7] == "active" ? "" : *row[9]},
                {"games", std::stoll(*row[10])},
                {"deletedGames", std::stoll(*row[11])},
                {"gift", row[12]->empty() ? json(nullptr) : json{{"plan", row[12]->substr(0, row[12]->find(' '))}, {"endsAt", row[12]->substr(row[12]->find(' ') + 1)}}},
                {"from", *row[13]}};
    }

    // Every account with its games, newest first, a word looks in emails, names and usernames
    Response list(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        std::string search = request.query_value("search");
        int page = std::max(0, std::atoi(request.query_value("page").c_str()));
        auto &database = ansekai::db::thread_connection();
        std::string where = "WHERE $1 = '' OR u.email ILIKE '%' || $1 || '%' OR u.display_name ILIKE '%' || $1 || '%' OR u.username ILIKE '%' || $1 || '%' OR u.came_from = $1";
        json users = json::array();

        for (const auto &row : database.query("SELECT " ANSEKAI_USER_ROW " FROM users u " + where + " ORDER BY u.created_at DESC LIMIT $2 OFFSET $3",
                                              {search, std::to_string(kUsersPerPage), std::to_string(page * kUsersPerPage)}))
        {
            users.push_back(user_row(row));
        }

        auto total = database.query("SELECT count(*) FROM users u " + where, {search});

        // The numbers on top of the list, for every account whatever the search is
        const auto counts = database.query("SELECT count(*), "
                                           "count(*) FILTER (WHERE u.status <> 'active' AND (u.status_until IS NULL OR u.status_until > now())), "
                                           "count(*) FILTER (WHERE u.created_at > now() - interval '7 days'), "
                                           "(SELECT count(*) FROM games g WHERE g.deleted_at IS NULL) FROM users u")
                                .front();

        // Where the accounts came from, the links with the most first. Anybody can put a name of his own into a link, so only so many are listed
        json came = json::array();

        for (const auto &row : database.query("SELECT came_from, count(*) FROM users WHERE came_from IS NOT NULL GROUP BY came_from ORDER BY count(*) DESC, came_from LIMIT $1", {std::to_string(kLabelsShown)}))
        {
            came.push_back({{"from", *row[0]}, {"accounts", std::stoll(*row[1])}});
        }

        return {.body = json{{"users", users},
                             {"total", std::stoll(*total.front()[0])},
                             {"perPage", kUsersPerPage},
                             {"cameFrom", came},
                             {"stats", {{"accounts", std::stoll(*counts[0])}, {"held", std::stoll(*counts[1])}, {"newThisWeek", std::stoll(*counts[2])}, {"games", std::stoll(*counts[3])}}}}
                        .dump()};
    }

    // Suspend or ban an account for some days or for good, or lift it, nothing of the account is deleted
    // A suspended account looks at its panel and changes nothing, a banned one can't sign in, the games of both stop everywhere
    Response hold(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("userId") || !body["userId"].is_string() || !body.contains("status") ||
            !body["status"].is_string())
        {
            return error_response(400, "invalid_request");
        }

        std::string user = ansekai::db::id(body["userId"].get<std::string>());
        std::string status = body["status"].get<std::string>();
        std::string reason = body.contains("reason") && body["reason"].is_string() ? body["reason"].get<std::string>() : "";
        bool forever = !body.contains("days") || body["days"].is_null();
        int days = !forever && body["days"].is_number_integer() ? body["days"].get<int>() : 0;

        if ((status != "active" && status != "suspended" && status != "banned") || (!forever && (days < 1 || days > kMaxHoldDays)) || reason.size() > kMaxReason)
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        auto target = database.query("SELECT is_admin FROM users WHERE id = $1", {user});

        if (target.empty())
        {
            return error_response(404, "user_not_found");
        }

        // The admin is the one who lifts holds, it can't hold itself out
        if (*target.front()[0] == "t")
        {
            return error_response(400, "cannot_hold_admin");
        }

        bool was_held = *database.query("SELECT status FROM users WHERE id = $1", {user}).front()[0] != "active";

        database.query("UPDATE users SET status = $2, status_until = CASE WHEN $3 = '' THEN NULL ELSE now() + ($3 || ' days')::interval END, status_reason = $4, "
                       "account_revision = account_revision + 1 WHERE id = $1",
                       {user, status, status == "active" || forever ? "" : std::to_string(days), status == "active" ? "" : reason});

        if (status == "banned")
        {
            database.query("DELETE FROM sessions WHERE user_id = $1", {user});
        }

        // Games here stop now, the homes of the others hear it with the account, a home that is down hears it with the next change
        if (status != "active")
        {
            ansekai::loops::stop_games_of(user);
        }

        ansekai::players::follow_hold(database, user);

        ansekai::network::homes::push_user(database, user);

        // The owner learns why its games stopped, and when they run again
        if (status != "active")
        {
            auto until = database.query("SELECT COALESCE(to_char(status_until AT TIME ZONE 'UTC', 'YYYY-MM-DD'), '') FROM users WHERE id = $1", {user});

            ansekai::mail::send_to_user(database, user, ansekai::mail::templates::kAccountHeld, {{"status", status}, {"until", *until.front()[0]}, {"reason", reason}});
        }
        else if (was_held)
        {
            ansekai::mail::send_to_user(database, user, ansekai::mail::templates::kAccountReleased);
        }

        return {.body = json{{"user", user_row(database.query("SELECT " ANSEKAI_USER_ROW " FROM users u WHERE u.id = $1", {user}).front())}}.dump()};
    }

    // The admin gives an account a paid plan for a number of months without payment, it ends by itself
    Response give_plan(const Request &request)
    {
        auto admin = ansekai::site::admin_of(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("userId") || !body["userId"].is_string() || !body.contains("plan") ||
            !body["plan"].is_string() || !body.contains("months") || !body["months"].is_number_integer())
        {
            return error_response(400, "invalid_request");
        }

        std::string user = ansekai::db::id(body["userId"].get<std::string>());
        auto &database = ansekai::db::thread_connection();
        auto months = body["months"].get<long long>();
        auto result = ansekai::billing::give_plan(database, user, body["plan"].get<std::string>(), months < 1 || months > ansekai::billing::kMaxGiftMonths ? 0 : static_cast<int>(months), admin->id);

        if (result == ansekai::billing::Gift::UnknownUser)
        {
            return error_response(404, "user_not_found");
        }

        if (result != ansekai::billing::Gift::Done)
        {
            return error_response(result == ansekai::billing::Gift::NotAbove ? 409 : 400, result == ansekai::billing::Gift::NotAbove ? "not_above" : "invalid_request");
        }

        return {.body = json{{"user", user_row(database.query("SELECT " ANSEKAI_USER_ROW " FROM users u WHERE u.id = $1", {user}).front())}}.dump()};
    }

    // The admin ends the paid plan of an account before its time
    Response cancel_plan(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("userId") || !body["userId"].is_string())
        {
            return error_response(400, "invalid_request");
        }

        std::string user = ansekai::db::id(body["userId"].get<std::string>());
        auto &database = ansekai::db::thread_connection();
        auto result = ansekai::billing::cancel_plan(database, user);

        if (result == ansekai::billing::Cancel::UnknownUser)
        {
            return error_response(404, "user_not_found");
        }

        if (result != ansekai::billing::Cancel::Done)
        {
            return error_response(result == ansekai::billing::Cancel::NothingToCancel ? 409 : 502, result == ansekai::billing::Cancel::NothingToCancel ? "nothing_to_cancel" : "paddle_failed");
        }

        return {.body = json{{"user", user_row(database.query("SELECT " ANSEKAI_USER_ROW " FROM users u WHERE u.id = $1", {user}).front())}}.dump()};
    }
} // namespace

/**
 * Add the routes of the accounts on the admin side
 */
void ansekai::site::add_user_routes(Router &router)
{
    router.add("GET", "/api/admin/users", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/users/hold", [](const Request &request) { return hold(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/users/gift", [](const Request &request) { return give_plan(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/users/cancel-plan", [](const Request &request) { return cancel_plan(request); }, RouteMode::Blocking);
}
