#include "anteiku/auth/routes.hpp"

#include "anteiku/auth/accounts.hpp"
#include "anteiku/auth/crypto.hpp"
#include "anteiku/auth/google.hpp"
#include "anteiku/mail/mail.hpp"
#include "anteiku/auth/plans.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/network/homes.hpp"
#include "anteiku/site/site.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <format>
#include <string>

/**
 * Usings
 */
using anteiku::auth::User;
using anteiku::core::Config;
using anteiku::http::error_response;
using anteiku::http::redirect_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr const char *kSessionCookie = "anteiku_session";
constexpr const char *kStateCookie = "anteiku_oauth_state";
constexpr int kSessionSeconds = 30 * 24 * 60 * 60;
constexpr int kStateSeconds = 10 * 60;
constexpr std::size_t kMinPasswordSize = 8;
constexpr std::size_t kMaxPasswordSize = 128;
constexpr std::size_t kMaxNameSize = 80;
constexpr std::size_t kStateSize = 32;

namespace
{
    std::string cookie_header(const Config &config, const char *name, const std::string &value, int max_age)
    {
        return std::format("{}={}; Path=/; HttpOnly; SameSite=Lax; Max-Age={}{}", name, value, max_age,
                           config.secure_cookies ? "; Secure" : "");
    }

    Response banned(const User &user)
    {
        return {.status = 403, .body = json{{"error", "account_banned"}, {"until", user.hold_until.empty() ? json(nullptr) : json(user.hold_until)}}.dump()};
    }

    json user_json(const User &user)
    {
        auto limit = anteiku::auth::find_plan(user.plan)->game_limit;

        json body = {{"id", user.id}, {"email", user.email}, {"displayName", user.display_name}, {"plan", std::string(anteiku::auth::find_plan(user.plan)->id)},
                     {"gameLimit", limit ? json(*limit) : json(nullptr)}, {"isAdmin", user.is_admin},
                     {"hold", user.hold.empty() ? json(nullptr) : json{{"status", user.hold}, {"until", user.hold_until.empty() ? json(nullptr) : json(user.hold_until)}}}};

        // Only the admin learns where its side is
        if (user.is_admin)
        {
            body["adminPath"] = anteiku::site::settings()->admin_path;
        }

        return body;
    }


    // Read a text field, a missing or wrong one gives empty text
    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // The owner hears about every sign in, a stranger in the account shows up in the inbox
    void tell_sign_in(const User &user, const Request &request)
    {
        auto now = std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::now());

        anteiku::mail::send(anteiku::db::thread_connection(), user.email, anteiku::mail::templates::kSignedIn,
                            {{"name", user.display_name}, {"time", std::format("{:%Y-%m-%d %H:%M}", now)}, {"address", anteiku::mail::client_address(request)}});
    }

    Response register_user(const Config &config, const Request &request)
    {
        if (!config.login_enabled)
        {
            return error_response(403, "login_disabled");
        }

        if (!anteiku::site::settings()->sign_up)
        {
            return error_response(403, "signup_disabled");
        }

        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string email = anteiku::auth::normalize_email(text_field(body, "email"));
        std::string password = text_field(body, "password");
        std::string name = text_field(body, "displayName");

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        if (password.size() < kMinPasswordSize || password.size() > kMaxPasswordSize)
        {
            return error_response(400, "invalid_password");
        }

        if (name.size() > kMaxNameSize)
        {
            return error_response(400, "invalid_name");
        }

        if (name.empty())
        {
            name = email.substr(0, email.find('@'));
        }

        // With pre-registration on the admin lets every new account in by hand
        if (anteiku::site::settings()->pre_registration)
        {
            return anteiku::site::pre_register(anteiku::db::thread_connection(), email, name, password);
        }

        auto user = anteiku::auth::create_user(anteiku::db::thread_connection(), email, name, password);

        if (!user)
        {
            return error_response(409, "email_taken");
        }

        anteiku::mail::send(anteiku::db::thread_connection(), user->email, anteiku::mail::templates::kWelcome, {{"name", user->display_name}});

        return anteiku::auth::signed_in(config, *user, 201);
    }

    Response login(const Config &config, const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        // The admin signs in with its name, everyone else with an email
        std::string typed = text_field(body, "email");
        std::string email = typed.find('@') == std::string::npos ? typed : anteiku::auth::normalize_email(typed);
        std::string password = text_field(body, "password");

        // A long password would only make the hash slower
        if (password.size() > kMaxPasswordSize)
        {
            return error_response(401, "invalid_credentials");
        }

        auto user = anteiku::auth::verify_login(anteiku::db::thread_connection(), email, password);

        if (!user)
        {
            // Someone who only left a request learns where it stands instead of a wrong password
            std::string state = anteiku::site::pre_registration_state(anteiku::db::thread_connection(), email, password);

            return error_response(state.empty() ? 401 : 403, state.empty() ? "invalid_credentials" : "pre_registration_" + state);
        }

        if (user->hold == "banned")
        {
            return banned(*user);
        }

        // Closed sign in never locks the admin out, it is the one who opens it again
        if (!user->is_admin && (!config.login_enabled || !anteiku::site::settings()->sign_in))
        {
            return error_response(403, "login_disabled");
        }

        tell_sign_in(*user, request);

        return anteiku::auth::signed_in(config, *user, 200);
    }

    Response logout(const Config &config, const Request &request)
    {
        if (!anteiku::auth::is_json(request))
        {
            return error_response(400, "invalid_request");
        }

        std::string_view token = request.cookie(kSessionCookie);

        if (!token.empty())
        {
            anteiku::auth::delete_session(anteiku::db::thread_connection(), token);
        }

        return {.body = "{}", .headers = {{"Set-Cookie", cookie_header(config, kSessionCookie, "", 0)}}};
    }

    Response me(const Request &request)
    {
        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        return {.body = json{{"user", user_json(*user)}}.dump()};
    }

    Response google_start(const Config &config)
    {
        if (!config.login_enabled || !anteiku::site::settings()->sign_in)
        {
            return redirect_response(config.public_url + "/login?error=login_disabled");
        }

        if (config.google_client_id.empty())
        {
            return redirect_response(config.public_url + "/login?error=google_not_configured");
        }

        std::string state = anteiku::auth::random_token(kStateSize);

        Response response = redirect_response(anteiku::auth::google_login_url(config, state));
        response.headers.emplace_back("Set-Cookie", cookie_header(config, kStateCookie, state, kStateSeconds));

        return response;
    }

    Response google_callback(const Config &config, const Request &request)
    {
        auto failed = [&](const char *code)
        {
            Response response = redirect_response(std::format("{}/login?error={}", config.public_url, code));
            response.headers.emplace_back("Set-Cookie", cookie_header(config, kStateCookie, "", 0));

            return response;
        };

        // A login that started before the switch must not finish after it
        if (!config.login_enabled || !anteiku::site::settings()->sign_in)
        {
            return failed("login_disabled");
        }

        std::string state = request.query_value("state");

        // Only the browser that started the login has this cookie
        if (state.empty() || state != request.cookie(kStateCookie))
        {
            return failed("google_failed");
        }

        auto profile = anteiku::auth::google_profile(config, request.query_value("code"));

        if (!profile)
        {
            return failed("google_failed");
        }

        std::string email = anteiku::auth::normalize_email(profile->email);
        std::string name = profile->name.empty() ? email.substr(0, email.find('@')) : profile->name;

        auto &database = anteiku::db::thread_connection();
        User user;

        // A new Google account is a sign up
        if (!anteiku::site::settings()->sign_up && database.query("SELECT 1 FROM identities WHERE provider = 'google' AND provider_user_id = $1", {profile->id}).empty())
        {
            return failed("signup_disabled");
        }

        // A new Google account waits like any other sign up when the admin lets accounts in by hand
        if (anteiku::site::settings()->pre_registration && database.query("SELECT 1 FROM identities WHERE provider = 'google' AND provider_user_id = $1", {profile->id}).empty() &&
            database.query("SELECT 1 FROM users WHERE email = $1", {email}).empty())
        {
            return failed(anteiku::site::pre_register_google(database, profile->id, email, name) == "rejected" ? "pre_registration_rejected" : "pre_registration_pending");
        }

        if (anteiku::auth::google_user(database, profile->id, email, name, user) == anteiku::auth::GoogleLogin::EmailTaken)
        {
            return failed("email_taken");
        }

        if (user.hold == "banned")
        {
            return failed("account_banned");
        }

        tell_sign_in(user, request);

        std::string token = anteiku::auth::create_session(database, user.id);

        Response response = redirect_response(config.public_url + "/dashboard");
        response.headers.emplace_back("Set-Cookie", cookie_header(config, kStateCookie, "", 0));
        response.headers.emplace_back("Set-Cookie", cookie_header(config, kSessionCookie, token, kSessionSeconds));

        return response;
    }
} // namespace

/**
 * Answer with the user and start a session in the cookie
 */
Response anteiku::auth::signed_in(const Config &config, const User &user, int status)
{
    std::string token = anteiku::auth::create_session(anteiku::db::thread_connection(), user.id);

    return {.status = status,
            .body = json{{"user", user_json(user)}}.dump(),
            .headers = {{"Set-Cookie", cookie_header(config, kSessionCookie, token, kSessionSeconds)}}};
}

/**
 * Does the request say that its body is JSON
 */
bool anteiku::auth::is_json(const Request &request)
{
    return request.header("Content-Type").starts_with("application/json");
}

/**
 * Get the user of the session cookie
 */
std::optional<User> anteiku::auth::request_user(const Request &request)
{
    // A node has no sessions, the main signs who the user is
    if (anteiku::site::settings()->role == "node")
    {
        auto ticket = anteiku::network::homes::read_ticket(request);
        auto rows = ticket && ticket->user != "-"
                        ? anteiku::db::thread_connection().query("SELECT id, COALESCE(email, ''), display_name, plan, COALESCE(username, ''), false FROM users WHERE id = $1",
                                                                 {ticket->user})
                        : anteiku::db::Rows{};

        if (rows.empty())
        {
            return std::nullopt;
        }

        const auto &row = rows.front();

        // The main already turned away what a held account may not do, the node only needs who it is
        return User{*row[0], *row[1], *row[2], *row[3], *row[4], false, "", ""};
    }

    std::string_view token = request.cookie(kSessionCookie);

    if (token.empty())
    {
        return std::nullopt;
    }

    return anteiku::auth::session_user(anteiku::db::thread_connection(), token);
}

/**
 * Add the routes of /api/auth
 */
void anteiku::auth::add_routes(Router &router, const Config &config)
{
    router.add("POST", "/api/auth/register", [&config](const Request &request) { return register_user(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/login", [&config](const Request &request) { return login(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/logout", [&config](const Request &request) { return logout(config, request); }, RouteMode::Blocking);
    router.add("GET", "/api/auth/me", [](const Request &request) { return me(request); }, RouteMode::Blocking);
    router.add("GET", "/api/auth/google", [&config](const Request &) { return google_start(config); });
    router.add("GET", "/api/auth/google/callback", [&config](const Request &request) { return google_callback(config, request); }, RouteMode::Blocking);
}

/**
 * Refuse a change of the panel from an account the admin suspended
 */
std::optional<Response> anteiku::auth::refuse_held(const Request &request)
{
    bool panel = request.path == "/api/games" || request.path == "/api/plan" || request.path == "/api/game" || request.path.starts_with("/api/game/");

    if (request.method == "GET" || !panel)
    {
        return std::nullopt;
    }

    auto user = request_user(request);

    if (!user || user->hold != "suspended")
    {
        return std::nullopt;
    }

    return Response{.status = 403, .body = json{{"error", "account_suspended"}, {"until", user->hold_until.empty() ? json(nullptr) : json(user->hold_until)}}.dump()};
}
