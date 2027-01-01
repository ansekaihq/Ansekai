#include "ansekai/auth/accounts.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/oauth/oauth.hpp"

#include <algorithm>
#include <cctype>
#include <format>

/**
 * Usings
 */
using Database = ansekai::db::Database;
using DatabaseError = ansekai::db::DatabaseError;
using User = ansekai::auth::User;

/**
 * Constants
 */
constexpr std::size_t kMaxEmailSize = 254;
constexpr std::size_t kMaxLabelSize = 32;
constexpr std::size_t kTokenSize = 32;
constexpr const char *kSessionLifetime = "30 days";
constexpr int kReadyMinutes = 10; // Right after a sign in with everything the admin side asks for the code by mail alone

// The columns user_from reads. The hold of an account is two of them: what it is now and until when, a hold whose time passed reads as none
#define ANSEKAI_USER(prefix)                                                                                                                            \
    prefix "id, COALESCE(" prefix "email, ''), " prefix "display_name, " prefix "plan, COALESCE(" prefix "username, ''), " prefix "is_admin, "           \
    "CASE WHEN " prefix "status <> 'active' AND (" prefix "status_until IS NULL OR " prefix "status_until > now()) THEN " prefix "status ELSE '' END, " \
    "COALESCE(to_char(" prefix "status_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), " prefix "access_epoch"

namespace
{
    User user_from(const ansekai::db::Row &row)
    {
        return {*row[0], *row[1], *row[2], *row[3], *row[4], *row[5] == "t", *row[6], *row[7], std::stoi(*row[8])};
    }
} // namespace

/**
 * Make the text lower case and check that it looks like an email
 */
std::string ansekai::auth::normalize_email(std::string_view email)
{
    std::size_t at = email.find('@');

    if (email.empty() || email.size() > kMaxEmailSize || at == 0 || at == std::string_view::npos ||
        email.find('.', at) == std::string_view::npos || email.back() == '.' ||
        std::ranges::any_of(email, [](unsigned char letter) { return std::isspace(letter) || std::iscntrl(letter); }))
    {
        return {};
    }

    std::string lower(email);
    std::ranges::transform(lower, lower.begin(), [](unsigned char letter) { return std::tolower(letter); });

    return lower;
}

/**
 * The label of a link
 */
std::string ansekai::auth::clean_label(std::string_view label)
{
    bool good = label.size() <= kMaxLabelSize && std::ranges::all_of(label, [](char letter) { return (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') || letter == '-'; });

    return good ? std::string(label) : "";
}

/**
 * An email without its name
 */
std::string ansekai::auth::masked_email(const std::string &email)
{
    std::size_t at = email.find('@');
    std::size_t first = 1;

    while (first < email.size() && (static_cast<unsigned char>(email[first]) & 0xC0) == 0x80)
    {
        first++;
    }

    return email.empty() || at == std::string::npos ? "" : email.substr(0, std::min(first, at)) + "•••" + email.substr(at);
}

/**
 * Create an account
 */
std::optional<User> ansekai::auth::create_user(Database &database, const std::string &email,
                                               const std::string &display_name, const std::string &password)
{
    return create_user_hashed(database, email, display_name, hash_password(password));
}

/**
 * Create an account with a password that is already hashed
 */
std::optional<User> ansekai::auth::create_user_hashed(Database &database, const std::string &email, const std::string &display_name,
                                                      const std::string &password_hash, const std::string &came_from)
{
    try
    {
        auto rows = database.query("INSERT INTO users (email, display_name, password_hash, came_from) VALUES ($1, $2, $3, NULLIF($4, '')) "
                                   "RETURNING " ANSEKAI_USER(""),
                                   {email, display_name, password_hash, clean_label(came_from)});

        return user_from(rows.front());
    }
    catch (const DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return std::nullopt;
        }

        throw;
    }
}

/**
 * Check a password
 */
std::optional<User> ansekai::auth::verify_login(Database &database, const std::string &name, const std::string &password)
{
    auto rows = database.query("SELECT " ANSEKAI_USER("") ", password_hash FROM users "
                               "WHERE email = $1 OR username = $1",
                               {name});

    if (rows.empty() || !rows.front()[9])
    {
        waste_password_check(password);
        return std::nullopt;
    }

    if (!verify_password(password, *rows.front()[9]))
    {
        return std::nullopt;
    }

    return user_from(rows.front());
}

/**
 * Is it the password of the account
 */
bool ansekai::auth::right_password(Database &database, const std::string &user_id, const std::string &password)
{
    auto rows = database.query("SELECT password_hash FROM users WHERE id = $1", {user_id});

    if (rows.empty() || !rows.front()[0])
    {
        waste_password_check(password);
        return false;
    }

    return verify_password(password, *rows.front()[0]);
}

/**
 * Find an account by its id
 */
std::optional<User> ansekai::auth::find_user(Database &database, const std::string &user_id)
{
    auto rows = database.query("SELECT " ANSEKAI_USER("") " FROM users WHERE id = $1",
                               {ansekai::db::id(user_id)});

    return rows.empty() ? std::nullopt : std::optional<User>(user_from(rows.front()));
}

/**
 * Create the admin
 */
std::optional<User> ansekai::auth::create_admin(Database &database, const std::string &username, const std::string &password)
{
    try
    {
        auto rows = database.query("INSERT INTO users (username, display_name, password_hash, is_admin, plan) VALUES ($1, $1, $2, true, 'live') "
                                   "RETURNING " ANSEKAI_USER(""),
                                   {username, hash_password(password)});

        return user_from(rows.front());
    }
    catch (const DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return std::nullopt;
        }

        throw;
    }
}

/**
 * Find or create the account of a Google user
 */
ansekai::auth::GoogleLogin ansekai::auth::google_user(Database &database, const std::string &google_id,
                                                      const std::string &email, const std::string &display_name, User &user, const std::string &came_from)
{
    auto rows = database.query("SELECT " ANSEKAI_USER("u.") " FROM identities i "
                               "JOIN users u ON u.id = i.user_id "
                               "WHERE i.provider = 'google' AND i.provider_user_id = $1",
                               {google_id});

    if (!rows.empty())
    {
        user = user_from(rows.front());
        return GoogleLogin::Done;
    }

    try
    {
        // A sign up for a game jam has one open already, this is a part of it then
        ansekai::db::Transaction transaction(database);

        rows = database.query("INSERT INTO users (email, display_name, came_from) VALUES ($1, $2, NULLIF($3, '')) "
                              "RETURNING " ANSEKAI_USER(""),
                              {email, display_name, clean_label(came_from)});

        user = user_from(rows.front());

        database.query("INSERT INTO identities (provider, provider_user_id, user_id) VALUES ('google', $1, $2)",
                       {google_id, user.id});
        transaction.commit();
    }
    catch (const DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return GoogleLogin::EmailTaken;
        }

        throw;
    }

    return GoogleLogin::Done;
}

/**
 * Open a session
 */
std::optional<std::string> ansekai::auth::create_session(Database &database, const User &user, bool proven)
{
    std::string token = random_token(kTokenSize);

    // The row of the account is held for this one statement: what ends its access comes before it and the session isn't made, or after it and ends the session too.
    // An admin without an email has no code by mail to wait for, so a sign in that gave the rest opens the admin side as well
    auto made = database.query(std::format("INSERT INTO sessions (token_hash, user_id, expires_at, admin_ready_at, admin_until) "
                                           "SELECT $1, id, now() + $3::interval, CASE WHEN $5::boolean AND is_admin THEN now() END, "
                                           "CASE WHEN $5::boolean AND is_admin AND COALESCE(email, '') = '' THEN now() + interval '{} hours' END "
                                           "FROM users WHERE id = $2 AND access_epoch = $4 FOR SHARE RETURNING 1",
                                           kAdminHours),
                               {sha256_hex(token), user.id, kSessionLifetime, std::to_string(user.access_epoch), proven ? "true" : "false"});

    return made.empty() ? std::nullopt : std::optional(token);
}

/**
 * Where a session stands on the admin side
 */
ansekai::auth::AdminSession ansekai::auth::admin_session(Database &database, std::string_view token)
{
    auto rows = database.query(std::format("SELECT COALESCE(admin_until > now(), false), COALESCE(admin_ready_at > now() - interval '{} minutes', false) FROM sessions "
                                           "WHERE token_hash = $1 AND expires_at > now()",
                                           kReadyMinutes),
                               {sha256_hex(token)});

    return rows.empty() ? AdminSession{} : AdminSession{*rows.front()[0] == "t", *rows.front()[1] == "t"};
}

/**
 * Open the admin side for a session
 */
bool ansekai::auth::open_admin(Database &database, std::string_view token)
{
    return !database.query(std::format("UPDATE sessions SET admin_until = now() + interval '{} hours' WHERE token_hash = $1 AND expires_at > now() RETURNING 1", kAdminHours),
                           {sha256_hex(token)})
                .empty();
}

/**
 * Close the admin side of a session
 */
void ansekai::auth::lock_admin(Database &database, std::string_view token)
{
    // Who locks it leaves the computer, so what the sign in proved a moment ago goes too
    database.query("UPDATE sessions SET admin_until = NULL, admin_ready_at = NULL WHERE token_hash = $1", {sha256_hex(token)});
}

/**
 * End everything that opens the account
 */
void ansekai::auth::close_access(Database &database, const std::string &user_id, std::string_view keep)
{
    ansekai::db::Transaction transaction(database);

    // The row of the account first: a session or a token that is being made waits here and finds the new epoch, or is there already and ends below
    database.query("UPDATE users SET access_epoch = access_epoch + 1 WHERE id = $1", {user_id});
    database.query("DELETE FROM sessions WHERE user_id = $1 AND token_hash <> $2", {user_id, sha256_hex(keep)});
    database.query("UPDATE sessions SET admin_until = NULL, admin_ready_at = NULL WHERE user_id = $1", {user_id});
    database.query("DELETE FROM email_codes WHERE user_id = $1", {user_id});
    database.query("DELETE FROM second_factor_tickets WHERE user_id = $1", {user_id});
    ansekai::oauth::end_all(database, user_id);
    transaction.commit();
}

/**
 * Get the user of a token
 */
std::optional<User> ansekai::auth::session_user(Database &database, std::string_view token)
{
    auto rows = database.query("SELECT " ANSEKAI_USER("u.") " FROM sessions s "
                               "JOIN users u ON u.id = s.user_id "
                               "WHERE s.token_hash = $1 AND s.expires_at > now()",
                               {sha256_hex(token)});

    // A banned account is signed out everywhere, a suspended one still looks around
    if (rows.empty() || *rows.front()[6] == "banned")
    {
        return std::nullopt;
    }

    return user_from(rows.front());
}

/**
 * Close the session of a token
 */
void ansekai::auth::delete_session(Database &database, std::string_view token)
{
    database.query("DELETE FROM sessions WHERE token_hash = $1", {sha256_hex(token)});
}
