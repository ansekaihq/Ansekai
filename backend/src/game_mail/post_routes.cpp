#include "ansekai/game_mail/post.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/ses.hpp"
#include "ansekai/game_mail/testers.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iostream>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kMostWanted = 10000000;
constexpr std::size_t kMaxPurpose = 1000;
constexpr int kPageSize = 50;

namespace
{
    std::string text_in(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    int number_in(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_number_integer() && field->get<int64_t>() > 0 && field->get<int64_t>() <= kMostWanted ? field->get<int>() : 0;
    }

    // Another server hands a mail over. Only one of the network gets an answer here, and only the main has one
    Response member_send(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);

        if (!member || ansekai::site::settings()->role != "main")
        {
            return error_response(404, "not_found");
        }

        try
        {
            return {.body = ansekai::game_mail::handed_json(ansekai::game_mail::post::send(ansekai::core::parse_json(request.body), *member)).dump()};
        }
        catch (const std::exception &error)
        {
            std::cerr << "a mail of " << *member << " waits: " << std::string_view(error.what()).substr(0, 200) << std::endl;

            return {.body = ansekai::game_mail::handed_json({"later", "main_away", 20, "all"}).dump()};
        }
    }

    Response member_name(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);

        if (!member || ansekai::site::settings()->role != "main")
        {
            return error_response(404, "not_found");
        }

        return {.body = ansekai::game_mail::post::take_name(ansekai::core::parse_json(request.body), *member).dump()};
    }

    // What the settings of a game show. It is asked here and not at the home of the game: the day counts for all games of the developer, wherever they live
    Response ready(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);
        std::string game = request.query_value("game");

        if (!user || !request.header("Authorization").empty())
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(game) || database.query("SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {game, user->id}).empty())
        {
            return error_response(404, "game_not_found");
        }

        return {.body = ansekai::game_mail::post::overview(database, user->id, user->email, game).dump()};
    }

    // Whoever needs more asks for a number and says what for. Asking again replaces the question that waits
    Response ask(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);
        json body = ansekai::core::parse_json(request.body);

        if (!user || !request.header("Authorization").empty())
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (!user->hold.empty())
        {
            return error_response(403, "account_suspended");
        }

        if (!ansekai::game_mail::post::open())
        {
            return error_response(404, "ready_off");
        }

        auto &database = ansekai::db::thread_connection();
        int wanted = number_in(body, "wanted");
        auto purpose = ansekai::game_mail::clean_text(text_in(body, "purpose").substr(0, kMaxPurpose * 4), kMaxPurpose);
        auto standing = database.query(std::string("SELECT ") + ansekai::game_mail::kStandingColumns + " FROM users u WHERE u.id = $1", {user->id});

        if (standing.empty() || wanted <= ansekai::game_mail::mail_day(ansekai::game_mail::standing_from(standing.front(), 0)))
        {
            return error_response(400, "invalid_wanted");
        }

        if (!purpose || purpose->find_first_not_of(" \n\t") == std::string::npos)
        {
            return error_response(400, "invalid_purpose");
        }

        auto rows = database.query("INSERT INTO mail_limit_requests AS r (user_id, wanted, purpose) VALUES ($1, $2::int, $3) ON CONFLICT (user_id) DO UPDATE SET wanted = $2::int, purpose = $3, "
                                   "created_at = CASE WHEN r.status = 'pending' THEN r.created_at ELSE now() END, status = 'pending', granted = NULL, decided_at = NULL "
                                   "RETURNING created_at = now()",
                                   {user->id, std::to_string(wanted), *purpose});

        // One that only changed tells nobody again, and the words of the developer stay on the page of the admin
        if (*rows.front()[0] == "t")
        {
            for (const auto &admin : database.query("SELECT id FROM users WHERE is_admin AND email IS NOT NULL"))
            {
                ansekai::mail::send_to_user(database, *admin[0], ansekai::mail::templates::kMailLimitRequested, {{"account", user->email}, {"wanted", std::to_string(wanted)}});
            }
        }

        return {.status = 201, .body = json{{"request", {{"wanted", wanted}, {"status", "pending"}, {"granted", nullptr}}}}.dump()};
    }

    json requests_json(Database &database)
    {
        json list = json::array();

        for (const auto &row : database.query("SELECT r.user_id, COALESCE(u.email, ''), u.plan, r.wanted, r.purpose, to_char(r.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), COALESCE(u.mail_day_limit, 0) "
                                              "FROM mail_limit_requests r JOIN users u ON u.id = r.user_id WHERE r.status = 'pending' ORDER BY r.created_at LIMIT 100"))
        {
            list.push_back({{"userId", *row[0]}, {"email", *row[1]}, {"plan", *row[2]}, {"wanted", std::stoi(*row[3])}, {"purpose", *row[4]}, {"createdAt", *row[5]}, {"limit", std::stoi(*row[6])}});
        }

        return list;
    }

    // Developers with an address, those who sent the most today first
    json senders_json(Database &database, int page, bool &more)
    {
        json list = json::array();

        for (const auto &row : database.query(std::string("SELECT u.id, COALESCE(u.email, ''), "
                                                          "(SELECT string_agg(n.name, ' ' ORDER BY n.name) FROM ready_names n WHERE n.owner_id = u.id AND n.released_at IS NULL AND NOT n.closed), "
                                                          "count(m.id) FILTER (WHERE m.sending_at > now() - interval '1 day' AND m.kind <> 'test'), count(m.id) FILTER (WHERE m.kind <> 'test'), "
                                                          "count(m.id) FILTER (WHERE m.bounced_at IS NOT NULL), count(m.id) FILTER (WHERE m.complained_at IS NOT NULL), "
                                                          "COALESCE(u.mail_stopped_why, ''), ") +
                                                  ansekai::game_mail::kStandingColumns +
                                                  " FROM users u LEFT JOIN ready_mails m ON m.owner_id = u.id AND m.state IN ('sent', 'unsure') AND m.sending_at > now() - interval '7 days' "
                                                  "WHERE EXISTS (SELECT 1 FROM ready_names n WHERE n.owner_id = u.id AND n.released_at IS NULL AND NOT n.closed) OR u.mail_stopped IS NOT NULL OR u.mail_day_limit IS NOT NULL "
                                                  "GROUP BY u.id ORDER BY 4 DESC, 5 DESC, u.id LIMIT $1 OFFSET $2",
                                              {std::to_string(kPageSize + 1), std::to_string(page * kPageSize)}))
        {
            auto standing = ansekai::game_mail::standing_from(row, 8);
            json names = json::array();
            std::string all = row[2].value_or("");

            for (std::size_t start = 0; start < all.size();)
            {
                auto end = std::min(all.find(' ', start), all.size());

                names.push_back(all.substr(start, end - start));
                start = end + 1;
            }

            list.push_back({{"userId", *row[0]}, {"email", *row[1]}, {"names", names}, {"day", ansekai::game_mail::mail_day(standing)}, {"limit", standing.approved == 0 ? json(nullptr) : json(standing.approved)},
                            {"plan", standing.plan}, {"today", std::stoll(*row[3])}, {"week", std::stoll(*row[4])}, {"bounced", std::stoll(*row[5])}, {"complained", std::stoll(*row[6])},
                            {"stopped", standing.stopped.empty() ? json(nullptr) : json(standing.stopped)}, {"why", *row[7]}});
        }

        more = list.size() > static_cast<std::size_t>(kPageSize);

        if (more)
        {
            list.erase(list.end() - 1);
        }

        return list;
    }

    Response admin_page(Database &database, int page = 0)
    {
        json view = ansekai::game_mail::post::admin_view(database);
        bool more = false;
        int64_t promised = 0;

        for (const auto &row : database.query(std::string("SELECT ") + ansekai::game_mail::kStandingColumns + " FROM users u WHERE EXISTS (SELECT 1 FROM ready_names n WHERE n.owner_id = u.id "
                                              "AND n.released_at IS NULL AND NOT n.closed)"))
        {
            promised += ansekai::game_mail::mail_day(ansekai::game_mail::standing_from(row, 0));
        }

        view["requests"] = requests_json(database);
        view["senders"] = senders_json(database, page, more);
        view["more"] = more;
        view["promised"] = promised;

        return {.body = view.dump()};
    }

    Response admin_show(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        return admin_page(ansekai::db::thread_connection(), std::clamp(std::atoi(request.query_value("page").c_str()), 0, 10000));
    }

    // Everything the admin changes: the page as it is after it comes back, or the word for what is wrong
    template <typename Change> Response admin_change(const Request &request, Change change)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        std::string wrong = change(database, body);

        return wrong.empty() ? admin_page(database) : error_response(wrong == "user_not_found" || wrong == "request_not_found" || wrong == "name_not_found" ? 404 : 409, wrong);
    }

    // A number for a developer, nothing takes it away again. It belongs to the plan the account has now
    std::string set_limit(Database &database, const std::string &user, int number)
    {
        json view = ansekai::game_mail::post::admin_view(database);
        double most = view["account"].is_object() ? view["account"]["day"].get<double>() : 0;

        if (number > 0 && most > 0 && number > most)
        {
            return "above_our_own";
        }

        auto plan = database.query("SELECT plan FROM users WHERE id = $1", {user});

        // It would change nothing, and its developer would hear that more is possible now
        if (number > 0 && !plan.empty() && number <= ansekai::game_mail::mail_day({*plan.front()[0], 0, "", ""}))
        {
            return "not_above_the_plan";
        }

        auto rows = database.query("UPDATE users SET mail_day_limit = NULLIF($2::int, 0), mail_day_plan = CASE WHEN $2::int = 0 THEN NULL ELSE plan END, account_revision = account_revision + 1 WHERE id = $1 RETURNING 1",
                                   {user, std::to_string(number)});

        if (rows.empty())
        {
            return "user_not_found";
        }

        ansekai::game_mail::try_again(database, user);
        ansekai::network::homes::push_user(database, user);

        return "";
    }

    std::string decide(Database &database, const json &body)
    {
        std::string user = text_in(body, "userId");
        bool approve = text_in(body, "decision") == "approve";
        int granted = number_in(body, "granted");

        if (!is_uuid(user) || (!approve && text_in(body, "decision") != "reject") || (approve && granted == 0))
        {
            return "invalid_decision";
        }

        if (database.query("SELECT 1 FROM mail_limit_requests WHERE user_id = $1 AND status = 'pending'", {user}).empty())
        {
            return "request_not_found";
        }

        if (approve)
        {
            if (std::string wrong = set_limit(database, user, granted); !wrong.empty())
            {
                return wrong;
            }
        }

        database.query("UPDATE mail_limit_requests SET status = $2, granted = NULLIF($3::int, 0), decided_at = now() WHERE user_id = $1", {user, approve ? "approved" : "rejected", std::to_string(approve ? granted : 0)});
        ansekai::mail::send_to_user(database, user, ansekai::mail::templates::kMailLimitDecided, {{"granted", approve ? std::to_string(granted) : ""}});

        return "";
    }

    std::string change_limit(Database &database, const json &body)
    {
        std::string user = text_in(body, "userId");

        return !is_uuid(user) ? "user_not_found" : set_limit(database, user, number_in(body, "perDay"));
    }

    std::string change_stop(Database &database, const json &body)
    {
        std::string user = text_in(body, "userId");
        bool stop = body.contains("stopped") && body["stopped"] == json(true);
        auto rows = is_uuid(user) ? database.query("SELECT COALESCE(mail_stopped_why, '') FROM users WHERE id = $1", {user}) : ansekai::db::Rows{};

        if (rows.empty())
        {
            return "user_not_found";
        }

        // Its tenant is stopped over there, lifting it here would only bring the next mail back
        if (!stop && *rows.front()[0] == "amazon")
        {
            return "stopped_by_amazon";
        }

        ansekai::game_mail::post::stop(database, user, stop ? "all" : "", "admin");

        return "";
    }

    // A name that shouldn't be one of ours: its game loses it and nobody gets it again
    std::string close_name(Database &database, const json &body)
    {
        auto rows = database.query("UPDATE ready_names SET closed = true, released_at = COALESCE(released_at, now()) WHERE name = $1 RETURNING 1", {text_in(body, "name")});

        return rows.empty() ? "name_not_found" : "";
    }

    // Who said never again to invitations meant it, only that person can take it back
    std::string open_mailbox(Database &database, const json &body)
    {
        auto rows = database.query("DELETE FROM ready_blocked WHERE to_key = $1 AND reason <> 'invites' RETURNING 1", {ansekai::game_mail::testers::key_of(text_in(body, "address"))});

        return rows.empty() ? "address_not_blocked" : "";
    }
} // namespace

/**
 * Add the routes
 */
void ansekai::game_mail::post::add_routes(Router &router)
{
    router.add("POST", "/api/network/mail/send", [](const Request &request) { return member_send(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/mail/name", [](const Request &request) { return member_name(request); }, RouteMode::Blocking);
    router.add("GET", "/api/mail/ready", [](const Request &request) { return ready(request); }, RouteMode::Blocking);
    router.add("POST", "/api/mail/limit", [](const Request &request) { return ask(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/mail", [](const Request &request) { return admin_show(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/check", [](const Request &request) { return admin_change(request, [](Database &, const json &) { check(); return ses::configured() ? std::string() : std::string("not_configured"); }); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/switch", [](const Request &request) { return admin_change(request, [](Database &database, const json &body) { return turn(database, body.contains("on") && body["on"] == json(true)) ? std::string() : std::string("check_first"); }); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/decide", [](const Request &request) { return admin_change(request, decide); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/limit", [](const Request &request) { return admin_change(request, change_limit); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/stop", [](const Request &request) { return admin_change(request, change_stop); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/name", [](const Request &request) { return admin_change(request, close_name); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/mailbox", [](const Request &request) { return admin_change(request, open_mailbox); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/mail/counts", [](const Request &request) { return admin_change(request, [](Database &database, const json &) { count_from_now(database); return std::string(); }); }, RouteMode::Blocking);
    testers::add_routes(router);
}
