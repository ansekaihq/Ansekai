#include "ansekai/auth/accounts.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/oauth/oauth.hpp"

#include <algorithm>
#include <cctype>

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
constexpr std::size_t kTokenSize = 32;
constexpr const char *kSessionLifetime = "30 days";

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
                                                      const std::string &password_hash)
{
    try
    {
        auto rows = database.query("INSERT INTO users (email, display_name, password_hash) VALUES ($1, $2, $3) "
                                   "RETURNING " ANSEKAI_USER(""),
                                   {email, display_name, password_hash});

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
                                                      const std::string &email, const std::string &display_name, User &user)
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

        rows = database.query("INSERT INTO users (email, display_name) VALUES ($1, $2) "
                              "RETURNING " ANSEKAI_USER(""),
                              {email, display_name});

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
std::optional<std::string> ansekai::auth::create_session(Database &database, const User &user)
{
    std::string token = random_token(kTokenSize);

    // The row of the account is held for this one statement: what ends its access comes before it and the session isn't made, or after it and ends the session too
    auto made = database.query("INSERT INTO sessions (token_hash, user_id, expires_at) "
                               "SELECT $1, id, now() + $3::interval FROM users WHERE id = $2 AND access_epoch = $4 FOR SHARE RETURNING 1",
                               {sha256_hex(token), user.id, kSessionLifetime, std::to_string(user.access_epoch)});

    return made.empty() ? std::nullopt : std::optional(token);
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
