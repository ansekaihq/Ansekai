#include "ansekai/auth/routes.hpp"

#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/codes.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/deploy_keys.hpp"
#include "ansekai/auth/google.hpp"
#include "ansekai/auth/second_factor.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/oauth/oauth.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/jams/jams.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/legal.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <format>
#include <optional>
#include <string>

/**
 * Usings
 */
using ansekai::auth::CodeCheck;
using ansekai::auth::User;
namespace codes = ansekai::auth::codes;
using ansekai::core::Config;
using ansekai::http::error_response;
using ansekai::http::redirect_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr const char *kSessionCookie = "ansekai_session";
constexpr const char *kStateCookie = "ansekai_oauth_state";
constexpr const char *kJamCookie = "ansekai_jam";
constexpr const char *kDeviceCookie = "ansekai_device";
constexpr const char *kLabelKey = "the label of a link";
constexpr int kSessionSeconds = 30 * 24 * 60 * 60;
constexpr int kDeviceDays = 180;
constexpr int kDevicesKept = 10; // Browsers of one account, an older one waits with strangers again
constexpr int kStateSeconds = 10 * 60;
constexpr std::size_t kMinPasswordSize = 8;
constexpr std::size_t kMaxPasswordSize = 128;
constexpr std::size_t kMaxNameSize = 80;
constexpr std::size_t kMaxAvatarSize = 256 * 1024; // The panel sends 256 pixels a side, far below this
constexpr std::size_t kStateSize = 32;
constexpr int kLoginWindow = 15 * 60;   // Wrong passwords of one account: 10 from one address in this window, then it waits as long
constexpr int kLoginsFromOne = 10;
constexpr int kLoginsFromAll = 50;      // After this many from everywhere an address has only a few tries
constexpr int kLoginsFew = 3;
constexpr ansekai::limits::Rule kSignUps{ansekai::limits::Scope::SameIp, 3600, 30, 0};      // Sign ups of an address in an hour, a class shares one
constexpr ansekai::limits::Rule kSignUpsOfLine{ansekai::limits::Scope::SameIp, 3600, 100, 0}; // And of a whole line of IPv6

namespace
{
    std::string cookie_header(const Config &config, const char *name, const std::string &value, int max_age)
    {
        return std::format("{}={}; Path=/; HttpOnly; SameSite=Lax; Max-Age={}{}", name, value, max_age,
                           config.secure_cookies ? "; Secure" : "");
    }

    // A browser that signed in to the account: only sign ins read it, a script can't
    std::string remember_device(const Config &config, const std::string &user_id)
    {
        auto &database = ansekai::db::thread_connection();
        std::string token = ansekai::auth::random_token(32);

        database.query("INSERT INTO login_devices (token_hash, user_id) VALUES ($1, $2)", {ansekai::auth::sha256_hex(token), user_id});
        database.query(std::format("DELETE FROM login_devices WHERE user_id = $1 AND (created_at < now() - interval '{} days' OR token_hash NOT IN "
                                   "(SELECT token_hash FROM login_devices WHERE user_id = $1 ORDER BY created_at DESC LIMIT {}))",
                                   kDeviceDays, kDevicesKept),
                       {user_id});

        return std::format("{}={}; Path=/api/auth; HttpOnly; SameSite=Strict; Max-Age={}{}", kDeviceCookie, token, kDeviceDays * 24 * 60 * 60,
                           config.secure_cookies ? "; Secure" : "");
    }

    Response banned(const User &user)
    {
        return {.status = 403, .body = json{{"error", "account_banned"}, {"until", user.hold_until.empty() ? json(nullptr) : json(user.hold_until)}}.dump()};
    }

    json user_json(const User &user)
    {
        auto &database = ansekai::db::thread_connection();
        auto plan = ansekai::auth::plan_or_free(user.plan);
        auto limit = plan.game_limit;

        // Each game jam it is in gives it a place for one more game. The panel then calls what it has custom
        json standing = ansekai::jams::standing_of(database, user.id, user.plan);

        json body = {{"id", user.id}, {"email", user.email}, {"displayName", user.display_name}, {"plan", plan.id},
                     {"gameLimit", limit ? json(*limit + standing["places"].get<int>()) : json(nullptr)}, {"jamPlaces", standing["free"]}, {"custom", standing["custom"]}, {"isAdmin", user.is_admin},
                     {"hold", user.hold.empty() ? json(nullptr) : json{{"status", user.hold}, {"until", user.hold_until.empty() ? json(nullptr) : json(user.hold_until)}}}};

        // What the panel says about the own plan on every page, with its limits: a plan that isn't sold any more stands nowhere else. A dearer one is offered only while there is one to buy, on a server without limits nobody needs any
        bool dearer = plan.id != ansekai::auth::kUnlimited && ansekai::auth::sold_plans().back().cents > plan.cents;

        body["planInfo"] = {{"id", plan.id}, {"name", plan.name}, {"cents", plan.cents}, {"dearer", dearer}, {"limits", ansekai::auth::plan_json(plan)["limits"]}};

        // Games locked for the game limit of the plan and a payment that failed, the panel warns about both at the top
        body["lockedGames"] = std::stoll(*database.query("SELECT count(*) FROM games WHERE owner_id = $1 AND locked_at IS NOT NULL AND deleted_at IS NULL", {user.id}).front()[0]);
        body["paymentFailed"] = !database.query("SELECT 1 FROM billing_subscriptions WHERE user_id = $1 AND status = 'past_due' LIMIT 1", {user.id}).empty();

        // Why the games are locked: the last subscription ended after a payment that failed, or the plan ended some other way
        body["lockedByPayment"] = !database.query("SELECT 1 FROM (SELECT status, was_past_due FROM billing_subscriptions WHERE user_id = $1 ORDER BY updated_at DESC LIMIT 1) s "
                                                  "WHERE s.status = 'past_due' OR (s.was_past_due AND s.status NOT IN ('active', 'trialing'))",
                                                  {user.id})
                                           .empty();

        // Only the admin learns where its side is
        if (user.is_admin)
        {
            body["adminPath"] = ansekai::site::settings()->admin_path;
        }

        // The picture changes its address with every new one, so a browser can keep it for good
        auto picture = ansekai::db::thread_connection().query("SELECT (extract(epoch FROM avatar_at) * 1000)::bigint FROM users WHERE id = $1 AND avatar IS NOT NULL", {user.id});
        body["avatar"] = picture.empty() ? json(nullptr) : json("/api/account/avatar?v=" + *picture.front()[0]);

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

        ansekai::mail::send(ansekai::db::thread_connection(), user.email, ansekai::mail::templates::kSignedIn,
                            {{"name", user.display_name}, {"time", std::format("{:%Y-%m-%d %H:%M}", now)}, {"address", ansekai::mail::client_address(request)}});
    }

    // The step waits for the code that went to the email, the browser keeps the ticket for it
    Response code_sent(const std::string &ticket, const std::string &email)
    {
        return {.status = 202, .body = json{{"code", {{"ticket", ticket}, {"email", email}}}}.dump()};
    }

    Response code_failed(CodeCheck check)
    {
        return check == CodeCheck::Wrong ? error_response(401, "wrong_code") : error_response(410, "code_expired");
    }

    // Sign ups of one address, and of one line of IPv6 that has thousands of networks. This machine is the panel itself
    std::optional<Response> too_many_sign_ups(const Request &request)
    {
        static ansekai::limits::Limiter limiter;

        if (ansekai::site::is_local(request))
        {
            return std::nullopt;
        }

        auto verdict = limiter.check("signup", {.rules = {kSignUps}, .allow = {}, .block = {}}, request.peer);

        if (verdict.status == 0)
        {
            verdict = limiter.check("signup:line", {.rules = {kSignUpsOfLine}, .allow = {}, .block = {}}, ansekai::limits::line_of(request.peer));
        }

        if (verdict.status == 0)
        {
            return std::nullopt;
        }

        return Response{.status = 429,
                        .body = json{{"error", "too_many_codes"}, {"retryAfter", verdict.retry_after}}.dump(),
                        .headers = {{"Retry-After", std::to_string(verdict.retry_after)}}};
    }

    Response register_user(const Config &config, const Request &request)
    {
        if (!config.login_enabled)
        {
            return error_response(403, "login_disabled");
        }

        if (!ansekai::site::settings()->sign_up)
        {
            return error_response(403, "signup_disabled");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));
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

        // The box of the terms and the privacy policy is ticked or there is no account, the browser can't leave it out
        if (!ansekai::site::accepted_terms(body))
        {
            return error_response(400, "terms_required");
        }

        if (name.empty())
        {
            name = email.substr(0, email.find('@'));
        }

        // Each new address is a new mail, a flood of them would leave no room for the codes of others
        if (auto refused = too_many_sign_ups(request))
        {
            return *refused;
        }

        auto &database = ansekai::db::thread_connection();

        // A taken email answers like a free one, or the sign up would tell which addresses have accounts: its owner reads in the mail that it has one.
        // The hash runs on both ways, it takes a moment and its absence would tell the same by the time of the answer
        bool taken = !database.query("SELECT 1 FROM users WHERE email = $1", {email}).empty();
        std::string hash = ansekai::auth::hash_password(password);

        // Nothing is made until the code shows that the email is the one of who signs up
        auto ticket = taken ? ansekai::auth::send_taken(database, codes::kSignUp, email) : ansekai::auth::send_code(database, codes::kSignUp, {email, "", name, hash, 0, ansekai::auth::clean_label(text_field(body, "from"))});

        return code_sent(ticket, email);
    }

    Response register_code(const Config &config, const Request &request)
    {
        if (!config.login_enabled)
        {
            return error_response(403, "login_disabled");
        }

        if (!ansekai::site::settings()->sign_up)
        {
            return error_response(403, "signup_disabled");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        auto result = ansekai::auth::check_code(database, codes::kSignUp, text_field(body, "ticket"), text_field(body, "code"));

        if (result.check != CodeCheck::Done)
        {
            return code_failed(result.check);
        }

        const auto &waiting = result.ticket;
        bool by_hand = ansekai::site::settings()->pre_registration;
        std::optional<User> user;
        bool from_jam = false;

        {
            // The code of a game jam is a yes for everybody who has it, and who signs up with it is in the jam at once. The jam is held until the account
            // and its place are both there: a jam never makes more accounts than it has places, and none without its place
            ansekai::db::Transaction transaction(database);
            auto jam = ansekai::jams::opened_by(database, text_field(body, "jam"), text_field(body, "jamCode"));

            from_jam = jam && !(by_hand && ansekai::site::turned_away(database, waiting.email));

            if (from_jam || !by_hand)
            {
                user = ansekai::auth::create_user_hashed(database, waiting.email, waiting.display_name, waiting.password_hash, waiting.came_from);

                if (!user)
                {
                    return error_response(409, "email_taken");
                }

                if (from_jam)
                {
                    ansekai::jams::enter(database, *jam, user->id);
                }

                transaction.commit();
            }
        }

        // With pre-registration on the admin lets every other new account in by hand, the terms were accepted all the same
        if (!user)
        {
            ansekai::site::record_acceptance(database, "", waiting.email, "sign_up", "pre-registration", request.peer);
            return ansekai::site::pre_register(database, waiting.email, waiting.display_name, waiting.password_hash, waiting.came_from);
        }

        ansekai::site::record_acceptance(database, user->id, user->email, "sign_up", from_jam ? "jam" : "", request.peer);
        ansekai::site::close_request(database, user->email);
        ansekai::mail::send(database, user->email, ansekai::mail::templates::kWelcome, {{"name", user->display_name}});

        return ansekai::auth::signed_in(config, *user, 201);
    }

    // A new email for the account that is signed in, it is only kept once the code sent to it comes back
    // The admin is made with a name and no email, Paddle and the mails of the site need one
    // The kind of a picture by its first bytes, the type a client claims counts for nothing
    std::optional<std::string> picture_type(std::string_view bytes)
    {
        if (bytes.starts_with("\x89PNG\r\n\x1a\n"))
        {
            return "image/png";
        }

        if (bytes.starts_with("\xff\xd8\xff"))
        {
            return "image/jpeg";
        }

        if (bytes.size() >= 12 && bytes.starts_with("RIFF") && bytes.substr(8, 4) == "WEBP")
        {
            return "image/webp";
        }

        return std::nullopt;
    }

    std::string trimmed(std::string_view text)
    {
        auto blank = [](unsigned char letter) { return std::isspace(letter) != 0; };

        while (!text.empty() && blank(text.front()))
        {
            text.remove_prefix(1);
        }

        while (!text.empty() && blank(text.back()))
        {
            text.remove_suffix(1);
        }

        return std::string(text);
    }

    // Bytes go to PostgreSQL as hex, a text value can't hold every byte
    std::string hex_of(std::string_view bytes)
    {
        static constexpr char kDigits[] = "0123456789abcdef";
        std::string text;

        text.reserve(bytes.size() * 2);

        for (unsigned char byte : bytes)
        {
            text += kDigits[byte >> 4];
            text += kDigits[byte & 0x0f];
        }

        return text;
    }

    std::string bytes_of_hex(std::string_view text)
    {
        auto digit = [](char letter) { return letter <= '9' ? letter - '0' : letter - 'a' + 10; };
        std::string bytes;

        bytes.reserve(text.size() / 2);

        for (std::size_t index = 0; index + 1 < text.size(); index += 2)
        {
            bytes += static_cast<char>(digit(text[index]) << 4 | digit(text[index + 1]));
        }

        return bytes;
    }

    Response change_name(const Request &request)
    {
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

        std::string name = trimmed(text_field(body, "displayName"));

        if (name.empty() || name.size() > kMaxNameSize)
        {
            return error_response(400, "invalid_name");
        }

        ansekai::db::thread_connection().query("UPDATE users SET display_name = $1 WHERE id = $2", {name, user->id});
        user->display_name = name;

        return {.body = json{{"user", user_json(*user)}}.dump()};
    }

    Response change_avatar(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        // A type a form can't send, so another site can't post one even if a cookie went along
        if (!request.header("Content-Type").starts_with("image/"))
        {
            return error_response(415, "invalid_avatar");
        }

        if (request.body.size() > kMaxAvatarSize)
        {
            return error_response(413, "avatar_too_large");
        }

        auto type = picture_type(request.body);

        if (!type)
        {
            return error_response(400, "invalid_avatar");
        }

        ansekai::db::thread_connection().query("UPDATE users SET avatar = decode($1, 'hex'), avatar_type = $2, avatar_at = now() WHERE id = $3",
                                               {hex_of(request.body), *type, user->id});

        return {.body = json{{"user", user_json(*user)}}.dump()};
    }

    Response remove_avatar(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        ansekai::db::thread_connection().query("UPDATE users SET avatar = NULL, avatar_type = NULL, avatar_at = NULL WHERE id = $1", {user->id});

        return {.body = json{{"user", user_json(*user)}}.dump()};
    }

    // Only to its own account, a picture is nobody else's business yet
    Response avatar(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto rows = ansekai::db::thread_connection().query("SELECT encode(avatar, 'hex'), avatar_type FROM users WHERE id = $1 AND avatar IS NOT NULL", {user->id});

        if (rows.empty())
        {
            return error_response(404, "not_found");
        }

        Response response{.content_type = *rows.front()[1], .body = bytes_of_hex(*rows.front()[0])};

        // The address changes with the picture, a picture that can't run anything is all the browser gets
        response.headers.emplace_back("Cache-Control", "private, max-age=31536000, immutable");
        response.headers.emplace_back("X-Content-Type-Options", "nosniff");
        response.headers.emplace_back("Content-Security-Policy", "default-src 'none'");

        return response;
    }

    std::optional<Response> too_many_logins(const Request &request, const std::string &name, bool known, ansekai::limits::Guesses::Try &taken);
    void right_login(const Request &request, const std::string &name, bool known, const ansekai::limits::Guesses::Try &taken);

    // The password of an account, empty for one that signs in with Google alone
    std::optional<std::string> password_of(ansekai::db::Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT password_hash FROM users WHERE id = $1", {user_id});

        return rows.empty() ? std::nullopt : rows.front()[0];
    }

    // A new email takes the account to another inbox, and a new password can follow it there: a session alone could be stolen, so the password of the account
    // says it is its owner. An account without one, of Google, gets a code at the address it has too, and both codes move it
    Response change_email(const Request &request)
    {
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

        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        auto &database = ansekai::db::thread_connection();

        // A taken email answers like a free one after the password, the account couldn't tell whose addresses are here
        bool taken = !database.query("SELECT 1 FROM users WHERE email = $1", {email}).empty();
        auto password = password_of(database, user->id);

        if (password)
        {
            if (auto refused = ansekai::auth::check_password(request, user->id, text_field(body, "password")))
            {
                return *refused;
            }
        }
        else if (user->email.empty())
        {
            return error_response(409, "password_required");
        }

        // The codes of the admin side go to this address, so an admin with an authenticator app gives its code before they go to another one
        if (user->is_admin && ansekai::auth::second_factor::required(database, user->id))
        {
            if (auto refused = ansekai::auth::second_factor::ask_app(database, *user, text_field(body, "second")))
            {
                return *refused;
            }
        }

        auto ticket = taken ? ansekai::auth::send_taken(database, codes::kEmail, email) : ansekai::auth::send_code(database, codes::kEmail, {email, user->id, "", "", user->access_epoch});

        if (password)
        {
            return code_sent(ticket, email);
        }

        auto current = ansekai::auth::send_code(database, codes::kEmail, {user->email, user->id, "", "", user->access_epoch});

        return {.status = 202, .body = json{{"code", {{"ticket", ticket}, {"email", email}}}, {"current", {{"ticket", current}, {"email", user->email}}}}.dump()};
    }

    Response change_email_code(const Request &request)
    {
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

        auto &database = ansekai::db::thread_connection();

        // An account without a password shows the code of the address it has first, before the code of the new one is used up
        if (!password_of(database, user->id) && !user->email.empty())
        {
            if (text_field(body, "currentTicket").empty() || text_field(body, "currentCode").empty())
            {
                return error_response(400, "current_code_required");
            }

            auto current = ansekai::auth::check_code(database, codes::kEmail, text_field(body, "currentTicket"), text_field(body, "currentCode"));

            if (current.check != CodeCheck::Done)
            {
                return code_failed(current.check);
            }

            if (current.ticket.user_id != user->id || current.ticket.email != user->email)
            {
                return error_response(410, "code_expired");
            }
        }

        auto result = ansekai::auth::check_code(database, codes::kEmail, text_field(body, "ticket"), text_field(body, "code"));

        if (result.check != CodeCheck::Done)
        {
            return code_failed(result.check);
        }

        // The code was asked for by this account, another session can't use it to take the email
        if (result.ticket.user_id != user->id)
        {
            return error_response(410, "code_expired");
        }

        try
        {
            ansekai::db::Transaction transaction(database);

            // The code counts for the account as it was when it was asked for
            if (database.query("UPDATE users SET email = $1, account_revision = account_revision + 1 WHERE id = $2 AND access_epoch = $3 RETURNING 1",
                               {result.ticket.email, user->id, std::to_string(result.ticket.access_epoch)})
                    .empty())
            {
                return error_response(410, "code_expired");
            }

            // The browsers that knew the account under its old address wait with strangers again, and everything else that opens it ends,
            // like after a new password: a stolen session, a token or a code that waits in the old inbox doesn't outlive the move
            database.query("DELETE FROM login_devices WHERE user_id = $1", {user->id});
            ansekai::auth::close_access(database, user->id, request.cookie(kSessionCookie));
            transaction.commit();
        }
        catch (const ansekai::db::DatabaseError &error)
        {
            if (error.unique_violation())
            {
                return error_response(409, "email_taken");
            }

            throw;
        }

        ansekai::network::homes::push_user(database, user->id);

        // The old address hears where the account went, an owner who didn't do it knows at once
        if (!user->email.empty() && user->email != result.ticket.email)
        {
            ansekai::mail::send(database, user->email, ansekai::mail::templates::kEmailChanged, {{"name", user->display_name}, {"email", result.ticket.email}});
        }

        return {.body = json{{"email", result.ticket.email}}.dump()};
    }

    std::string lowered(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

        return text;
    }

    // The limit of one address doesn't stop many addresses on one account, this one counts the wrong passwords of the account.
    // An account that doesn't exist counts the same, so a wait tells nothing about who has one. A browser that signed in to the account before
    // counts alone. This machine counts too: every user of the server reaches the port of the panel
    ansekai::limits::Guesses &guesses()
    {
        static ansekai::limits::Guesses guesses(kLoginWindow, kLoginsFromOne, kLoginsFromAll, kLoginsFew);

        return guesses;
    }

    std::string guesses_of(const std::string &name, bool known)
    {
        return (known ? "device:" : "login:") + lowered(name);
    }

    std::optional<Response> too_many_logins(const Request &request, const std::string &name, bool known, ansekai::limits::Guesses::Try &taken)
    {
        taken = guesses().take(guesses_of(name, known), request.peer);

        if (taken.wait == 0)
        {
            return std::nullopt;
        }

        return Response{.status = 429,
                        .body = json{{"error", "too_many_logins"}, {"retryAfter", taken.wait}}.dump(),
                        .headers = {{"Retry-After", std::to_string(taken.wait)}}};
    }

    // The password was right, the try doesn't count
    void right_login(const Request &request, const std::string &name, bool known, const ansekai::limits::Guesses::Try &taken)
    {
        guesses().give_back(guesses_of(name, known), request.peer, taken);
    }

    Response login(const Config &config, const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        // The admin signs in with its name, everyone else with an email
        std::string typed = text_field(body, "email");
        std::string email = typed.find('@') == std::string::npos ? typed : ansekai::auth::normalize_email(typed);
        std::string password = text_field(body, "password");

        // A long password would only make the hash slower
        if (password.size() > kMaxPasswordSize)
        {
            return error_response(401, "invalid_credentials");
        }

        bool known = ansekai::auth::known_device(request, email);

        ansekai::limits::Guesses::Try taken;

        if (auto refused = too_many_logins(request, email, known, taken))
        {
            return *refused;
        }

        auto user = ansekai::auth::verify_login(ansekai::db::thread_connection(), email, password);

        if (!user)
        {
            // Someone who only left a request learns where it stands instead of a wrong password
            std::string state = ansekai::site::pre_registration_state(ansekai::db::thread_connection(), email, password);

            return error_response(state.empty() ? 401 : 403, state.empty() ? "invalid_credentials" : "pre_registration_" + state);
        }

        right_login(request, email, known, taken);

        if (user->hold == "banned")
        {
            return banned(*user);
        }

        // Closed sign in never locks the admin out, it is the one who opens it again
        if (!user->is_admin && (!config.login_enabled || !ansekai::site::settings()->sign_in))
        {
            return error_response(403, "login_disabled");
        }

        // The admin signs in with its name and password alone, even with an email: a mail server that fails must not lock out who fixes it
        if (user->is_admin || user->email.empty())
        {
            // An admin with an authenticator app gives its code first
            if (ansekai::auth::second_factor::required(ansekai::db::thread_connection(), user->id))
            {
                return {.body = json{{"secondFactor", {{"ticket", ansekai::auth::second_factor::ticket_for(ansekai::db::thread_connection(), *user, true)}}}}.dump()};
            }

            return ansekai::auth::signed_in(config, *user, 200);
        }

        // The password is right, the code in the inbox finishes the sign in
        auto ticket = ansekai::auth::send_code(ansekai::db::thread_connection(), codes::kSignIn, {user->email, user->id, user->display_name, "", user->access_epoch});

        return code_sent(ticket, user->email);
    }

    Response login_code(const Config &config, const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        auto result = ansekai::auth::check_code(database, codes::kSignIn, text_field(body, "ticket"), text_field(body, "code"));

        if (result.check != CodeCheck::Done)
        {
            return code_failed(result.check);
        }

        auto user = ansekai::auth::find_user(database, result.ticket.user_id);

        if (!user)
        {
            return error_response(410, "code_expired");
        }

        // The session is of the password this code came after, not of one that was set since
        user->access_epoch = result.ticket.access_epoch;

        // The account may have been held or sign in closed while the code was on the way
        if (user->hold == "banned")
        {
            return banned(*user);
        }

        if (!user->is_admin && (!config.login_enabled || !ansekai::site::settings()->sign_in))
        {
            return error_response(403, "login_disabled");
        }

        Response response = ansekai::auth::signed_in(config, *user, 200);

        if (response.status == 200)
        {
            tell_sign_in(*user, request);
        }

        return response;
    }

    // While signing in is closed only an admin gets a code: a new password ends the sessions of whoever took one, and that has to work on such a server too
    Response forgot(const Config &config, const Request &request)
    {
        bool closed = !config.login_enabled || !ansekai::site::settings()->sign_in;
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT id, display_name, access_epoch FROM users WHERE email = $1 AND (is_admin OR NOT $2::boolean)", {email, closed ? "true" : "false"});

        // An email without an account gets the same answer, nobody learns here who has one or whose is the admin's
        return code_sent(rows.empty() ? ansekai::auth::send_nothing(database, codes::kReset, email)
                                      : ansekai::auth::send_code(database, codes::kReset, {email, *rows.front()[0], *rows.front()[1], "", std::stoi(*rows.front()[2])}),
                         email);
    }

    Response reset_password(const Config &config, const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        // A password that can't be used never takes the code
        std::string password = text_field(body, "password");

        if (password.size() < kMinPasswordSize || password.size() > kMaxPasswordSize)
        {
            return error_response(400, "invalid_password");
        }

        auto &database = ansekai::db::thread_connection();
        auto result = ansekai::auth::check_code(database, codes::kReset, text_field(body, "ticket"), text_field(body, "code"));

        if (result.check != CodeCheck::Done)
        {
            return code_failed(result.check);
        }

        const std::string &id = result.ticket.user_id;
        std::string hash = ansekai::auth::hash_password(password);

        {
            ansekai::db::Transaction transaction(database);

            // The code counts for the account as it was when it was asked for: one that went to an address the account left since sets nothing
            if (database.query("UPDATE users SET password_hash = $2 WHERE id = $1 AND access_epoch = $3 RETURNING 1", {id, hash, std::to_string(result.ticket.access_epoch)}).empty())
            {
                return error_response(410, "code_expired");
            }

            // Whoever had the old password is out of everything it opened, and so is what waits for its last step
            database.query("DELETE FROM login_devices WHERE user_id = $1", {id});
            ansekai::auth::close_access(database, id);
            transaction.commit();
        }

        // The keys of its games belong to the tools that use them and go on, the owner hears how many there are
        auto keys = database.query("SELECT count(*) FROM deploy_keys k JOIN games g ON g.id = k.game_id WHERE g.owner_id = $1 AND g.deleted_at IS NULL", {id});

        ansekai::mail::send_to_user(database, id, ansekai::mail::templates::kPasswordChanged, {{"keys", std::stoll(*keys.front()[0])}});

        auto user = ansekai::auth::find_user(database, id);

        if (!user)
        {
            return error_response(410, "code_expired");
        }

        if (user->hold == "banned")
        {
            return banned(*user);
        }

        if (!user->is_admin && (!config.login_enabled || !ansekai::site::settings()->sign_in))
        {
            return error_response(403, "login_disabled");
        }

        // The inbox proves the email, not the authenticator app: an account with one still gives its code, like at every sign in
        if (ansekai::auth::second_factor::required(database, id))
        {
            return {.body = json{{"secondFactor", {{"ticket", ansekai::auth::second_factor::ticket_for(database, *user)}}}}.dump()};
        }

        return ansekai::auth::signed_in(config, *user, 200);
    }

    Response logout(const Config &config, const Request &request)
    {
        if (!ansekai::auth::is_json(request))
        {
            return error_response(400, "invalid_request");
        }

        std::string_view token = request.cookie(kSessionCookie);

        if (!token.empty())
        {
            ansekai::auth::delete_session(ansekai::db::thread_connection(), token);
        }

        return {.body = "{}", .headers = {{"Set-Cookie", cookie_header(config, kSessionCookie, "", 0)}}};
    }

    Response me(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        // The account page asks for the password before a new email, an account of Google has none to give
        json answer = user_json(*user);

        answer["hasPassword"] = password_of(ansekai::db::thread_connection(), user->id).has_value();

        return {.body = json{{"user", answer}}.dump()};
    }

    // The jam somebody came for, kept in the browser on the way over Google
    std::pair<std::string, std::string> jam_in(const Request &request)
    {
        std::string kept(request.cookie(kJamCookie));
        std::size_t dot = kept.find('.');

        return dot == std::string::npos ? std::pair<std::string, std::string>() : std::pair(kept.substr(0, dot), kept.substr(dot + 1));
    }

    Response google_start(const Config &config, const Request &request)
    {
        if (!config.login_enabled || !ansekai::site::settings()->sign_in)
        {
            return redirect_response(config.public_url + "/login?error=login_disabled");
        }

        if (config.google_client_id.empty())
        {
            return redirect_response(config.public_url + "/login?error=google_not_configured");
        }

        std::string state = ansekai::auth::random_token(kStateSize);

        // The label of the link goes the way over Google behind the state, locked: no cookie keeps it and Google reads nothing out of it
        std::string label = ansekai::auth::clean_label(request.query_value("from"));
        std::string key = label.empty() ? "" : ansekai::site::secrets::derived(kLabelKey);

        Response response = redirect_response(ansekai::auth::google_login_url(config, key.empty() ? state : state + "." + ansekai::auth::encrypt_text(key, label)));
        response.headers.emplace_back("Set-Cookie", cookie_header(config, kStateCookie, state, kStateSeconds));

        // One from an earlier try goes, else a sign in without a jam would end on its page
        bool for_jam = !ansekai::jams::path_of(request.query_value("jam"), request.query_value("jamCode")).empty();

        response.headers.emplace_back("Set-Cookie", for_jam ? cookie_header(config, kJamCookie, request.query_value("jam") + "." + request.query_value("jamCode"), kStateSeconds) : cookie_header(config, kJamCookie, "", 0));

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
        if (!config.login_enabled || !ansekai::site::settings()->sign_in)
        {
            return failed("login_disabled");
        }

        std::string state = request.query_value("state");
        std::string came_from;

        if (std::size_t dot = state.find('.'); dot != std::string::npos)
        {
            came_from = ansekai::auth::decrypt_text(ansekai::site::secrets::derived(kLabelKey), state.substr(dot + 1)).value_or("");
            state.resize(dot);
        }

        // Only the browser that started the login has this cookie
        if (state.empty() || state != request.cookie(kStateCookie))
        {
            return failed("google_failed");
        }

        auto profile = ansekai::auth::google_profile(config, request.query_value("code"));

        if (!profile)
        {
            return failed("google_failed");
        }

        std::string email = ansekai::auth::normalize_email(profile->email);
        std::string name = profile->name.empty() ? email.substr(0, email.find('@')) : profile->name;

        auto &database = ansekai::db::thread_connection();
        auto [jam, jam_code] = jam_in(request);
        User user;
        bool known = !database.query("SELECT 1 FROM identities WHERE provider = 'google' AND provider_user_id = $1", {profile->id}).empty();

        // A new Google account is a sign up
        if (!ansekai::site::settings()->sign_up && !known)
        {
            return failed("signup_disabled");
        }

        bool waits = false;

        {
            // Held until the account and its place in the jam are both there, like a sign up with an email. Who has an account already presses Join
            ansekai::db::Transaction transaction(database);
            auto place = known ? std::nullopt : ansekai::jams::opened_by(database, jam, jam_code);

            // A new Google account waits like any other sign up when the admin lets accounts in by hand
            waits = !known && ansekai::site::settings()->pre_registration && database.query("SELECT 1 FROM users WHERE email = $1", {email}).empty() &&
                    (!place || ansekai::site::turned_away(database, email, profile->id));

            if (!waits)
            {
                if (ansekai::auth::google_user(database, profile->id, email, name, user, came_from) == ansekai::auth::GoogleLogin::EmailTaken)
                {
                    return failed("email_taken");
                }

                if (place)
                {
                    ansekai::jams::enter(database, *place, user.id);
                }

                transaction.commit();
            }
        }

        if (waits)
        {
            return failed(ansekai::site::pre_register_google(database, profile->id, email, name, came_from) == "rejected" ? "pre_registration_rejected" : "pre_registration_pending");
        }

        // The button of Google says that going on accepts the terms, a first sign in is the sign up
        if (!known)
        {
            ansekai::site::record_acceptance(database, user.id, user.email, "sign_up", "google", request.peer);
            ansekai::site::close_request(database, user.email);
        }

        if (user.hold == "banned")
        {
            return failed("account_banned");
        }

        // Google proves the email, an account with an authenticator app still gives its code; the ticket alone opens nothing
        if (ansekai::auth::second_factor::required(database, user.id))
        {
            Response response = redirect_response(std::format("{}/login?second={}", config.public_url, ansekai::auth::second_factor::ticket_for(database, user)));
            response.headers.emplace_back("Set-Cookie", cookie_header(config, kStateCookie, "", 0));

            return response;
        }

        auto token = ansekai::auth::create_session(database, user);

        if (!token)
        {
            return failed("google_failed");
        }

        tell_sign_in(user, request);

        std::string jam_page = ansekai::jams::path_of(jam, jam_code);

        Response response = redirect_response(config.public_url + (jam_page.empty() ? "/dashboard" : jam_page));
        response.headers.emplace_back("Set-Cookie", cookie_header(config, kStateCookie, "", 0));
        response.headers.emplace_back("Set-Cookie", cookie_header(config, kJamCookie, "", 0));
        response.headers.emplace_back("Set-Cookie", cookie_header(config, kSessionCookie, *token, kSessionSeconds));
        response.headers.emplace_back("Set-Cookie", remember_device(config, user.id));

        return response;
    }
} // namespace

/**
 * Answer with the user and start a session in the cookie
 */
Response ansekai::auth::signed_in(const Config &config, const User &user, int status, bool proven)
{
    auto token = ansekai::auth::create_session(ansekai::db::thread_connection(), user, proven);

    // The password changed between its check and here, the sign in starts again
    if (!token)
    {
        return error_response(410, "code_expired");
    }

    return {.status = status,
            .body = json{{"user", user_json(user)}}.dump(),
            .headers = {{"Set-Cookie", cookie_header(config, kSessionCookie, *token, kSessionSeconds)}, {"Set-Cookie", remember_device(config, user.id)}}};
}

/**
 * Ask for the password of a signed in account again
 */
std::optional<Response> ansekai::auth::check_password(const Request &request, const std::string &user_id, const std::string &typed)
{
    auto password = password_of(ansekai::db::thread_connection(), user_id);

    if (!password)
    {
        return std::nullopt;
    }

    if (typed.empty())
    {
        return error_response(400, "password_required");
    }

    // Guessing it counts like guessing a sign in
    ansekai::limits::Guesses::Try taken;

    if (auto refused = too_many_logins(request, "password:" + user_id, false, taken))
    {
        return refused;
    }

    if (typed.size() > kMaxPasswordSize || !ansekai::auth::verify_password(typed, *password))
    {
        return error_response(401, "wrong_password");
    }

    right_login(request, "password:" + user_id, false, taken);

    return std::nullopt;
}

/**
 * Has this browser signed in to the account before
 */
bool ansekai::auth::known_device(const Request &request, const std::string &name)
{
    std::string_view token = request.cookie(kDeviceCookie);

    if (token.empty() || name.empty())
    {
        return false;
    }

    return !ansekai::db::thread_connection()
                .query(std::format("SELECT 1 FROM login_devices d JOIN users u ON u.id = d.user_id WHERE d.token_hash = $1 AND (u.email = $2 OR u.username = $2 OR u.id::text = $2) "
                                   "AND d.created_at > now() - interval '{} days'",
                                   kDeviceDays),
                       {ansekai::auth::sha256_hex(token), name})
                .empty();
}

/**
 * Does the request say that its body is JSON
 */
bool ansekai::auth::is_json(const Request &request)
{
    return request.header("Content-Type").starts_with("application/json");
}

/**
 * Get the user of the session cookie
 */
std::optional<User> ansekai::auth::request_user(const Request &request)
{
    // A node has no sessions, the main signs who the user is
    if (ansekai::site::settings()->role == "node")
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        auto rows = ticket && ticket->user != "-"
                        ? ansekai::db::thread_connection().query("SELECT id, COALESCE(email, ''), display_name, plan, COALESCE(username, ''), false FROM users WHERE id = $1 "
                                                                 "AND NOT (status = 'banned' AND (status_until IS NULL OR status_until > now()))",
                                                                 {ticket->user})
                        : ansekai::db::Rows{};

        if (rows.empty())
        {
            return std::nullopt;
        }

        const auto &row = rows.front();

        // The main already turned away what a held account may not do, the node only needs who it is; a ban the main sent ends a ticket before it runs out
        return User{*row[0], *row[1], *row[2], *row[3], *row[4], false, "", ""};
    }

    std::string_view token = request.cookie(kSessionCookie);

    // Without a session a program may come with an OAuth token or a tool with a deploy key, each reaches only what it was given
    if (token.empty())
    {
        if (auto user = ansekai::oauth::oauth_user(request))
        {
            return user;
        }

        return ansekai::auth::deploy_user(request);
    }

    return ansekai::auth::session_user(ansekai::db::thread_connection(), token);
}

/**
 * Add the routes of /api/auth
 */
void ansekai::auth::add_routes(Router &router, const Config &config)
{
    router.add("POST", "/api/auth/register", [&config](const Request &request) { return register_user(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/register/code", [&config](const Request &request) { return register_code(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/login", [&config](const Request &request) { return login(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/login/code", [&config](const Request &request) { return login_code(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/forgot", [&config](const Request &request) { return forgot(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/reset", [&config](const Request &request) { return reset_password(config, request); }, RouteMode::Blocking);
    router.add("POST", "/api/auth/logout", [&config](const Request &request) { return logout(config, request); }, RouteMode::Blocking);
    router.add("GET", "/api/auth/me", [](const Request &request) { return me(request); }, RouteMode::Blocking);
    router.add("POST", "/api/account/email", [](const Request &request) { return change_email(request); }, RouteMode::Blocking);
    router.add("POST", "/api/account/email/code", [](const Request &request) { return change_email_code(request); }, RouteMode::Blocking);
    router.add("POST", "/api/account/name", [](const Request &request) { return change_name(request); }, RouteMode::Blocking);
    router.add("POST", "/api/account/avatar", [](const Request &request) { return change_avatar(request); }, RouteMode::Blocking);
    router.add("POST", "/api/account/avatar/remove", [](const Request &request) { return remove_avatar(request); }, RouteMode::Blocking);
    router.add("GET", "/api/account/avatar", [](const Request &request) { return avatar(request); }, RouteMode::Blocking);
    router.add("GET", "/api/auth/google", [&config](const Request &request) { return google_start(config, request); });
    router.add("GET", "/api/auth/google/callback", [&config](const Request &request) { return google_callback(config, request); }, RouteMode::Blocking);
}

/**
 * Refuse a change of the panel from an account the admin suspended
 */
std::optional<Response> ansekai::auth::refuse_held(const Request &request)
{
    bool panel = request.path == "/api/games" || request.path == "/api/plan" || request.path == "/api/game" || request.path.starts_with("/api/game/");

    if (request.method == "GET" || !panel)
    {
        return std::nullopt;
    }

    auto user = request_user(request);

    if (!user)
    {
        return std::nullopt;
    }

    if (user->hold == "suspended")
    {
        return Response{.status = 403, .body = json{{"error", "account_suspended"}, {"until", user->hold_until.empty() ? json(nullptr) : json(user->hold_until)}}.dump()};
    }

    // Nothing of a game over the game limit of the plan changes but deleting it, its owner picks which games stay open on /api/games/keep
    // Deleting is the one thing it allows, that is how an owner makes room
    if (request.path.starts_with("/api/game/") && request.path != "/api/game/delete")
    {
        // The same game every other check sees, a request that names two never gets here
        std::string game = ansekai::network::homes::request_game(request);

        if (game.size() == 36 && !ansekai::db::thread_connection().query("SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND locked_at IS NOT NULL AND deleted_at IS NULL", {ansekai::db::id(game), user->id}).empty())
        {
            return Response{.status = 423, .body = json{{"error", "game_locked"}}.dump()};
        }
    }

    return std::nullopt;
}
