#include "ansekai/auth/second_factor.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <vector>

/**
 * Usings
 */
using ansekai::auth::User;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using Database = ansekai::db::Database;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kStepSeconds = 30;
constexpr int kTicketMinutes = 5;
constexpr int kTicketTries = 5;
constexpr int kMaxFails = 10;        // Wrong codes of an account in the window, then it waits; whoever types them knows the password
constexpr int kFailWindowMinutes = 15;
constexpr std::size_t kMaxPasswordSize = 128; // A longer one only makes the hash slower
constexpr int kRecoveryCodes = 10;
constexpr std::size_t kRecoveryBytes = 8;       // 16 letters
constexpr std::size_t kOldRecoverySize = 10;    // Letters of the codes older builds gave, they work until they are used or made again
constexpr const char *kSessionCookie = "ansekai_session";
constexpr const char *kBase32 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

namespace
{
    enum class Check
    {
        Right,
        Wrong,
        Locked
    };

    std::vector<unsigned char> bytes_of_hex(const std::string &hex)
    {
        std::vector<unsigned char> bytes;

        for (std::size_t index = 0; index + 1 < hex.size(); index += 2)
        {
            bytes.push_back(static_cast<unsigned char>(std::stoi(hex.substr(index, 2), nullptr, 16)));
        }

        return bytes;
    }

    std::string base32(const std::vector<unsigned char> &bytes)
    {
        std::string text;
        uint32_t buffer = 0;
        int bits = 0;

        for (unsigned char byte : bytes)
        {
            buffer = (buffer << 8) | byte;
            bits += 8;

            while (bits >= 5)
            {
                text += kBase32[(buffer >> (bits - 5)) & 31];
                bits -= 5;
            }
        }

        if (bits > 0)
        {
            text += kBase32[(buffer << (5 - bits)) & 31];
        }

        return text;
    }

    std::vector<unsigned char> from_base32(const std::string &text)
    {
        std::vector<unsigned char> bytes;
        uint32_t buffer = 0;
        int bits = 0;

        for (char letter : text)
        {
            const char *found = std::strchr(kBase32, letter);

            if (letter == '\0' || found == nullptr)
            {
                continue;
            }

            buffer = (buffer << 5) | static_cast<uint32_t>(found - kBase32);
            bits += 5;

            if (bits >= 8)
            {
                bytes.push_back(static_cast<unsigned char>((buffer >> (bits - 8)) & 255));
                bits -= 8;
            }
        }

        return bytes;
    }

    // The six digits of a step, RFC 4226 over HMAC-SHA1 as every authenticator app does it
    std::string code_at(const std::vector<unsigned char> &key, int64_t step)
    {
        std::array<unsigned char, 8> counter{};
        unsigned char digest[EVP_MAX_MD_SIZE];
        std::size_t size = 0;

        for (int index = 7; index >= 0; index--, step >>= 8)
        {
            counter[static_cast<std::size_t>(index)] = static_cast<unsigned char>(step & 255);
        }

        if (EVP_Q_mac(nullptr, "HMAC", nullptr, "SHA1", nullptr, key.data(), key.size(), counter.data(), counter.size(), digest, sizeof(digest), &size) == nullptr)
        {
            throw std::runtime_error("hmac failed");
        }

        std::size_t offset = digest[size - 1] & 15;
        uint32_t value = ((digest[offset] & 127u) << 24) | (digest[offset + 1] << 16) | (digest[offset + 2] << 8) | digest[offset + 3];

        return std::format("{:06}", value % 1000000);
    }

    int64_t current_step()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() / kStepSeconds;
    }

    // People paste "123 456", "abcde-12345" or capitals
    std::string cleaned(const std::string &code)
    {
        std::string clean;

        for (char letter : code)
        {
            if (std::isalnum(static_cast<unsigned char>(letter)))
            {
                clean += static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
            }
        }

        return clean;
    }

    // A code of the app for the step before, now or after, a step that worked once never works again
    std::optional<int64_t> right_step(const std::string &secret, const std::string &code, int64_t last_step)
    {
        auto key = from_base32(secret);
        int64_t now = current_step();

        // A secret that couldn't be opened has no codes
        if (key.empty())
        {
            return std::nullopt;
        }

        for (int64_t step = now - 1; step <= now + 1; step++)
        {
            if (step > last_step && ansekai::auth::same_text(code_at(key, step), code))
            {
                return step;
            }
        }

        return std::nullopt;
    }

    // Who types the code: someone with the password only, or the admin in a browser that signed in before or is signed in now. The two count apart,
    // so whoever has the password can't keep the admin waiting
    enum class Who
    {
        Stranger,
        Admin
    };

    ansekai::limits::Guesses &admin_guesses()
    {
        static ansekai::limits::Guesses guesses(kFailWindowMinutes * 60, kMaxFails, kMaxFails, 0);

        return guesses;
    }

    // Take a try before the code is compared, in one statement: codes sent at once each take one. False when none is left in the window
    bool take_try(Database &database, const std::string &user_id, Who who)
    {
        if (who == Who::Admin)
        {
            return admin_guesses().take(user_id, "").wait == 0;
        }

        return !database.query(std::format("UPDATE users SET second_factor_fails = CASE WHEN second_factor_fails_since > now() - interval '{0} minutes' THEN second_factor_fails + 1 ELSE 1 END, "
                                           "second_factor_fails_since = CASE WHEN second_factor_fails_since > now() - interval '{0} minutes' THEN second_factor_fails_since ELSE now() END "
                                           "WHERE id = $1 AND NOT (second_factor_fails >= {1} AND COALESCE(second_factor_fails_since > now() - interval '{0} minutes', false)) RETURNING 1",
                                           kFailWindowMinutes, kMaxFails),
                               {user_id})
                    .empty();
    }

    void right_try(Database &database, const std::string &user_id, Who who)
    {
        if (who == Who::Admin)
        {
            admin_guesses().give_back(user_id, "", {});
            return;
        }

        database.query("UPDATE users SET second_factor_fails = 0 WHERE id = $1", {user_id});
    }

    // The tenth wrong code in the window tells the admins: someone has the password
    void tell_wrong(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT second_factor_fails, COALESCE(username, '') FROM users WHERE id = $1", {user_id});

        if (!rows.empty() && std::stoi(*rows.front()[0]) == kMaxFails)
        {
            ansekai::site::alerts::tell("Wrong second steps for the admin " + *rows.front()[1],
                                        std::format("{} wrong codes after a right password in {} minutes, its sign in waits. Change the password if it wasn't you.", kMaxFails,
                                                    kFailWindowMinutes));
        }
    }

    // A recovery code stands for the app: one that was used without the admin knowing means that someone else has the list
    void tell_recovery(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT COALESCE(username, ''), (SELECT count(*) FROM recovery_codes r WHERE r.user_id = u.id AND r.used_at IS NULL) FROM users u WHERE id = $1", {user_id});

        if (!rows.empty())
        {
            ansekai::site::alerts::tell("The admin " + *rows.front()[0] + " used a recovery code",
                                        "In place of a code of the authenticator app, " + *rows.front()[1] + " are left. Change the password and make new recovery codes if it wasn't you.");
        }
    }

    // A code of the app is used up with its step
    bool take_step(Database &database, const std::string &user_id, const std::string &secret, const std::string &last_step, const std::string &code)
    {
        auto step = right_step(ansekai::site::secrets::open(secret), code, std::stoll(last_step));

        // Two requests with the same code: only one moves the step
        return step && !database.query("UPDATE users SET totp_last_step = $2 WHERE id = $1 AND totp_last_step < $2 RETURNING 1", {user_id, std::to_string(*step)}).empty();
    }

    bool looks_like_recovery(const std::string &code)
    {
        return code.size() == kRecoveryBytes * 2 || code.size() == kOldRecoverySize;
    }

    bool take_recovery(Database &database, const std::string &user_id, const std::string &code)
    {
        auto used = database.query("UPDATE recovery_codes SET used_at = now() WHERE user_id = $1 AND code_hash = $2 AND used_at IS NULL RETURNING 1",
                                   {user_id, ansekai::auth::sha256_hex(code)});

        if (!used.empty())
        {
            tell_recovery(database, user_id);
        }

        return !used.empty();
    }

    // A code of the app or a recovery code of the account
    Check check(Database &database, const std::string &user_id, const std::string &typed, Who who, const char *secret_column = "totp_secret")
    {
        auto rows = database.query(std::format("SELECT COALESCE({}, ''), totp_last_step FROM users WHERE id = $1", secret_column), {user_id});

        if (rows.empty() || rows.front()[0]->empty())
        {
            return Check::Wrong;
        }

        if (!take_try(database, user_id, who))
        {
            return Check::Locked;
        }

        std::string code = cleaned(typed);
        bool right = code.size() == 6 ? take_step(database, user_id, *rows.front()[0], *rows.front()[1], code)
                                      : looks_like_recovery(code) && std::string_view(secret_column) == "totp_secret" && take_recovery(database, user_id, code);

        if (right)
        {
            right_try(database, user_id, who);
            return Check::Right;
        }

        if (who == Who::Stranger)
        {
            tell_wrong(database, user_id);
        }

        return Check::Wrong;
    }

    // A try of an admin that proves itself again, taken before anything is compared: its number in the window, or the seconds until the next one
    struct AdminTry
    {
        int number = 0;
        int wait = 0;
    };

    AdminTry take_admin_try(Database &database, const std::string &user_id)
    {
        const std::string running = std::format("COALESCE(admin_fails_since > now() - interval '{} minutes', false)", kFailWindowMinutes);
        auto taken = database.query(std::format("UPDATE users SET admin_fails = CASE WHEN {0} THEN admin_fails + 1 ELSE 1 END, admin_fails_since = CASE WHEN {0} THEN admin_fails_since ELSE now() END "
                                                "WHERE id = $1 AND NOT (admin_fails >= {1} AND {0}) RETURNING admin_fails",
                                                running, kMaxFails),
                                    {user_id});

        if (!taken.empty())
        {
            return {.number = std::stoi(*taken.front()[0])};
        }

        auto left = database.query(std::format("SELECT GREATEST(1, ceil(extract(epoch FROM admin_fails_since + interval '{} minutes' - now())))::int FROM users WHERE id = $1", kFailWindowMinutes),
                                   {user_id});

        return {.wait = left.empty() || !left.front()[0] ? 1 : std::stoi(*left.front()[0])};
    }

    // Only its own try comes back, the wrong ones of somebody else with the same session stay counted
    void give_admin_try_back(Database &database, const std::string &user_id)
    {
        database.query("UPDATE users SET admin_fails = GREATEST(admin_fails - 1, 0) WHERE id = $1", {user_id});
    }

    // Straight to the inbox of every admin: whoever sits on the session of one could turn the alerts off first
    void tell_admins_of_guesses(Database &database, const User &admin)
    {
        bool tr = ansekai::site::settings()->language == "tr";
        const std::string &name = admin.username.empty() ? admin.email : admin.username;
        json values = {{"state", tr ? "Uyarı" : "Notice"},
                       {"title", tr ? "Admin tarafında yanlış şifreler ya da kodlar: " + name : "Wrong passwords or codes on the admin side for " + name},
                       {"detail", tr ? std::format("{} dakikada {} yanlış deneme oldu, oturumu açık bir tarayıcıdan. Kritik işler {} dakika bekliyor. Bunu yapan sen değilsen şifreni değiştir, bu bütün oturumları kapatır.",
                                                   kFailWindowMinutes, kMaxFails, kFailWindowMinutes)
                                     : std::format("{} wrong tries in {} minutes, from a browser that is signed in. Critical actions wait {} minutes. If it wasn't you, change your password, it ends every session.",
                                                   kMaxFails, kFailWindowMinutes, kFailWindowMinutes)}};

        for (const auto &row : database.query("SELECT id FROM users WHERE is_admin AND COALESCE(email, '') <> ''"))
        {
            ansekai::mail::send_to_user(database, *row[0], ansekai::mail::templates::kAlert, values);
        }
    }

    // One try for everything the admin typed, given back when all of it is right
    std::optional<Response> ask_admin(Database &database, const User &admin, const std::string *password, const std::string &typed, bool recovery)
    {
        std::string code = cleaned(typed);

        // An empty field is no guess, and what was typed in the other one isn't told right or wrong
        if (password != nullptr && password->empty())
        {
            return error_response(401, "wrong_password");
        }

        if (code.empty())
        {
            return error_response(401, "wrong_code");
        }

        AdminTry taken = take_admin_try(database, admin.id);

        if (taken.wait > 0)
        {
            return Response{.status = 429,
                            .body = json{{"error", "too_many_tries"}, {"retryAfter", taken.wait}}.dump(),
                            .headers = {{"Retry-After", std::to_string(taken.wait)}}};
        }

        auto wrong = [&](const char *what)
        {
            if (taken.number == kMaxFails)
            {
                tell_admins_of_guesses(database, admin);
            }

            return error_response(401, what);
        };

        try
        {
            // The password first: a wrong one doesn't use up the code of the app
            if (password != nullptr && (password->size() > kMaxPasswordSize || !ansekai::auth::right_password(database, admin.id, *password)))
            {
                return wrong("wrong_password");
            }
        }
        catch (const ansekai::http::Busy &)
        {
            // Nothing was compared
            give_admin_try_back(database, admin.id);
            throw;
        }

        auto rows = database.query("SELECT COALESCE(totp_secret, ''), totp_last_step FROM users WHERE id = $1", {admin.id});
        bool right = !rows.empty() && !rows.front()[0]->empty() &&
                     (code.size() == 6 ? take_step(database, admin.id, *rows.front()[0], *rows.front()[1], code) : recovery && looks_like_recovery(code) && take_recovery(database, admin.id, code));

        if (!right)
        {
            return wrong("wrong_code");
        }

        give_admin_try_back(database, admin.id);

        return std::nullopt;
    }

    // Who may see and change the second step: an admin that has none yet, else one whose admin side is open
    std::optional<User> admin_of_step(const Request &request)
    {
        auto admin = ansekai::site::admin_before_second_step(request);

        if (admin && ansekai::site::second_step_required() && ansekai::auth::second_factor::required(ansekai::db::thread_connection(), admin->id))
        {
            return ansekai::site::admin_of(request);
        }

        return admin;
    }

    // Ten new recovery codes, the old ones stop working
    json new_recovery_codes(Database &database, const std::string &user_id)
    {
        json codes = json::array();

        database.query("DELETE FROM recovery_codes WHERE user_id = $1", {user_id});

        for (int index = 0; index < kRecoveryCodes; index++)
        {
            std::string code = ansekai::auth::random_token(kRecoveryBytes);

            database.query("INSERT INTO recovery_codes (user_id, code_hash) VALUES ($1::uuid, $2)", {user_id, ansekai::auth::sha256_hex(code)});
            codes.push_back(code.substr(0, 4) + "-" + code.substr(4, 4) + "-" + code.substr(8, 4) + "-" + code.substr(12));
        }

        return codes;
    }

    json state_of(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT totp_secret IS NOT NULL, (SELECT count(*) FROM recovery_codes r WHERE r.user_id = u.id AND r.used_at IS NULL) FROM users u WHERE id = $1",
                                   {user_id});

        return {{"enabled", !rows.empty() && *rows.front()[0] == "t"}, {"recoveryLeft", rows.empty() ? 0 : std::stoi(*rows.front()[1])}};
    }

    std::string code_of(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        return body.is_object() && body.contains("code") && body["code"].is_string() ? body["code"].get<std::string>().substr(0, 40) : "";
    }

    Response refused(Check result)
    {
        return result == Check::Locked ? error_response(429, "too_many_tries") : error_response(401, "wrong_code");
    }

    Response login_second(const ansekai::core::Config &config, const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("ticket") || !body["ticket"].is_string())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        auto ticket = database.query("UPDATE second_factor_tickets SET attempts = attempts + 1 WHERE ticket_hash = $1 AND expires_at > now() AND attempts < $2 "
                                     "AND access_epoch = (SELECT u.access_epoch FROM users u WHERE u.id = user_id) RETURNING user_id, access_epoch, with_password",
                                     {ansekai::auth::sha256_hex(body["ticket"].get<std::string>()), std::to_string(kTicketTries)});

        if (ticket.empty())
        {
            return error_response(410, "code_expired");
        }

        std::string user_id = *ticket.front()[0];
        Check result = check(database, user_id, code_of(request), ansekai::auth::known_device(request, user_id) ? Who::Admin : Who::Stranger);

        if (result != Check::Right)
        {
            return refused(result);
        }

        database.query("DELETE FROM second_factor_tickets WHERE ticket_hash = $1 OR expires_at < now()", {ansekai::auth::sha256_hex(body["ticket"].get<std::string>())});

        auto user = ansekai::auth::find_user(database, user_id);

        if (!user || user->hold == "banned")
        {
            return error_response(410, "code_expired");
        }

        // The session is of the password this ticket came from, not of one that was set since
        user->access_epoch = std::stoi(*ticket.front()[1]);

        return ansekai::auth::signed_in(config, *user, 200, *ticket.front()[2] == "t");
    }

    Response admin_state(const Request &request)
    {
        auto admin = admin_of_step(request);

        return admin ? Response{.body = state_of(ansekai::db::thread_connection(), admin->id).dump()} : error_response(404, "not_found");
    }

    // A new secret waits for its first code, the app shows it from the link or the key typed in
    Response admin_start(const Request &request)
    {
        auto admin = admin_of_step(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();

        if (state_of(database, admin->id)["enabled"].get<bool>())
        {
            return error_response(409, "already_enabled");
        }

        // A stolen session would turn it on with an app of its own and keep the admin out for good: a reset of the password asks for the code too
        json body = ansekai::core::parse_json(request.body);

        std::string typed = body.is_object() && body.contains("password") && body["password"].is_string() ? body["password"].get<std::string>() : "";

        // An admin without a password has nothing a stolen session lacks, it sets one first
        if (database.query("SELECT 1 FROM users WHERE id = $1 AND password_hash IS NOT NULL", {admin->id}).empty())
        {
            return error_response(409, "password_required");
        }

        if (auto refused = ansekai::auth::check_password(request, admin->id, typed))
        {
            return *refused;
        }

        std::string secret = base32(bytes_of_hex(ansekai::auth::random_token(20)));
        std::string label = admin->username.empty() ? admin->email : admin->username;
        std::string host = ansekai::site::settings()->node_name.empty() ? "Ansekai" : "Ansekai " + ansekai::site::settings()->node_name;

        database.query("UPDATE users SET totp_pending = $2 WHERE id = $1", {admin->id, ansekai::site::secrets::seal(secret)});

        auto escape = [](const std::string &text)
        {
            std::string escaped;

            for (unsigned char letter : text)
            {
                escaped += std::isalnum(letter) || letter == '-' || letter == '.' || letter == '_' ? std::string(1, static_cast<char>(letter)) : std::format("%{:02X}", letter);
            }

            return escaped;
        };

        return {.body = json{{"secret", secret}, {"uri", std::format("otpauth://totp/{}:{}?secret={}&issuer={}", escape(host), escape(label), secret, escape(host))}}
                            .dump()};
    }

    // The first right code turns it on: recovery codes once, everything else that opens the account of the admin ends
    Response admin_confirm(const Request &request)
    {
        auto admin = admin_of_step(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        Check result = check(database, admin->id, code_of(request), Who::Admin, "totp_pending");

        if (result != Check::Right)
        {
            return refused(result);
        }

        ansekai::db::Transaction transaction(database);

        database.query("UPDATE users SET totp_secret = totp_pending, totp_pending = NULL WHERE id = $1", {admin->id});
        ansekai::auth::close_access(database, admin->id, request.cookie(kSessionCookie));

        json codes = new_recovery_codes(database, admin->id);

        transaction.commit();

        json answer = state_of(database, admin->id);

        answer["recoveryCodes"] = codes;
        ansekai::site::alerts::tell("The second step of the admin " + admin->username + " was turned on", "From the admin side, with the password and a right code.");

        return {.body = answer.dump()};
    }

    // Turning it off or new recovery codes are critical: the guard asked for the password and both codes before this runs. Without the guard, like on a server
    // of its own at home, a code alone keeps a session left open on another computer from doing either
    Response admin_change(const Request &request, bool disable)
    {
        auto admin = admin_of_step(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        Check result = ansekai::site::second_step_required() ? Check::Right : check(database, admin->id, code_of(request), Who::Admin);

        if (result != Check::Right)
        {
            return refused(result);
        }

        if (disable)
        {
            ansekai::db::Transaction transaction(database);

            // The step of the last code goes with its secret, else the first code of a new app is refused for half a minute
            database.query("UPDATE users SET totp_secret = NULL, totp_pending = NULL, totp_last_step = 0 WHERE id = $1", {admin->id});
            database.query("DELETE FROM recovery_codes WHERE user_id = $1", {admin->id});
            transaction.commit();

            ansekai::site::alerts::tell("The second step of the admin " + admin->username + " was turned off", "From the admin side, with a right code.");

            return {.body = state_of(database, admin->id).dump()};
        }

        ansekai::db::Transaction transaction(database);
        json codes = new_recovery_codes(database, admin->id);

        transaction.commit();

        json answer = state_of(database, admin->id);

        answer["recoveryCodes"] = codes;

        return {.body = answer.dump()};
    }
} // namespace

/**
 * Does the account sign in with a second step
 */
bool ansekai::auth::second_factor::required(Database &database, const std::string &user_id)
{
    return !database.query("SELECT 1 FROM users WHERE id = $1 AND totp_secret IS NOT NULL", {user_id}).empty();
}

/**
 * A ticket for the second step
 */
std::string ansekai::auth::second_factor::ticket_for(Database &database, const User &user, bool with_password)
{
    std::string ticket = ansekai::auth::random_token(32);

    database.query(std::format("INSERT INTO second_factor_tickets (ticket_hash, user_id, access_epoch, with_password, expires_at) "
                               "VALUES ($1, $2::uuid, $3, $4, now() + interval '{} minutes')",
                               kTicketMinutes),
                   {ansekai::auth::sha256_hex(ticket), user.id, std::to_string(user.access_epoch), with_password ? "true" : "false"});

    return ticket;
}

/**
 * Ask an admin for its password and its code again
 */
std::optional<Response> ansekai::auth::second_factor::ask(Database &database, const User &admin, const std::string &password, const std::string &code, Codes codes)
{
    return ask_admin(database, admin, &password, code, codes == Codes::AppOrRecovery);
}

/**
 * Ask an admin for the code of its app
 */
std::optional<Response> ansekai::auth::second_factor::ask_app(Database &database, const User &admin, const std::string &code)
{
    return ask_admin(database, admin, nullptr, code, false);
}

/**
 * Add the routes
 */
void ansekai::auth::second_factor::add_routes(Router &router, const core::Config &config)
{
    router.add("POST", "/api/auth/login/second", [&config](const Request &request) { return login_second(config, request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/second-factor", admin_state, RouteMode::Blocking);
    router.add("POST", "/api/admin/second-factor/start", admin_start, RouteMode::Blocking);
    router.add("POST", "/api/admin/second-factor/confirm", admin_confirm, RouteMode::Blocking);
    router.add("POST", "/api/admin/second-factor/disable", [](const Request &request) { return admin_change(request, true); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/second-factor/recovery", [](const Request &request) { return admin_change(request, false); }, RouteMode::Blocking);
}
