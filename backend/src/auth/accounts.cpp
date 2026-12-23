#include "ansekai/auth/accounts.hpp"

#include "ansekai/auth/crypto.hpp"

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

// The hold of an account as two columns: what it is now and until when, a hold whose time passed reads as none
#define ANSEKAI_HOLD(prefix)                                                                                                            \
    "CASE WHEN " prefix "status <> 'active' AND (" prefix "status_until IS NULL OR " prefix "status_until > now()) THEN " prefix "status ELSE '' END, " \
    "COALESCE(to_char(" prefix "status_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), '')"

namespace
{
    User user_from(const ansekai::db::Row &row)
    {
        return {*row[0], *row[1], *row[2], *row[3], *row[4], *row[5] == "t", *row[6], *row[7]};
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
                                   "RETURNING id, COALESCE(email, ''), display_name, plan, COALESCE(username, ''), is_admin, " ANSEKAI_HOLD(""),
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
    auto rows = database.query("SELECT id, COALESCE(email, ''), display_name, plan, COALESCE(username, ''), is_admin, " ANSEKAI_HOLD("") ", password_hash FROM users "
                               "WHERE email = $1 OR username = $1",
                               {name});

    if (rows.empty() || !rows.front()[8])
    {
        waste_password_check(password);
        return std::nullopt;
    }

    if (!verify_password(password, *rows.front()[8]))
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
    auto rows = database.query("SELECT id, COALESCE(email, ''), display_name, plan, COALESCE(username, ''), is_admin, " ANSEKAI_HOLD("") " FROM users WHERE id = $1",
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
                                   "RETURNING id, '', display_name, plan, username, is_admin, '', ''",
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
    auto rows = database.query("SELECT u.id, COALESCE(u.email, ''), u.display_name, u.plan, COALESCE(u.username, ''), u.is_admin, " ANSEKAI_HOLD("u.") " FROM identities i "
                               "JOIN users u ON u.id = i.user_id "
                               "WHERE i.provider = 'google' AND i.provider_user_id = $1",
                               {google_id});

    if (!rows.empty())
    {
        user = user_from(rows.front());
        return GoogleLogin::Done;
    }

    database.execute("BEGIN");

    try
    {
        rows = database.query("INSERT INTO users (email, display_name) VALUES ($1, $2) "
                              "RETURNING id, COALESCE(email, ''), display_name, plan, COALESCE(username, ''), is_admin, " ANSEKAI_HOLD(""),
                              {email, display_name});

        user = user_from(rows.front());

        database.query("INSERT INTO identities (provider, provider_user_id, user_id) VALUES ('google', $1, $2)",
                       {google_id, user.id});
        database.execute("COMMIT");
    }
    catch (const DatabaseError &error)
    {
        database.execute("ROLLBACK");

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
std::string ansekai::auth::create_session(Database &database, const std::string &user_id)
{
    std::string token = random_token(kTokenSize);

    database.query("INSERT INTO sessions (token_hash, user_id, expires_at) "
                   "VALUES ($1, $2, now() + $3::interval)",
                   {sha256_hex(token), user_id, kSessionLifetime});

    return token;
}

/**
 * Get the user of a token
 */
std::optional<User> ansekai::auth::session_user(Database &database, std::string_view token)
{
    auto rows = database.query("SELECT u.id, COALESCE(u.email, ''), u.display_name, u.plan, COALESCE(u.username, ''), u.is_admin, " ANSEKAI_HOLD("u.") " FROM sessions s "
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
