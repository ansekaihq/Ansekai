#include "anteiku/players/players.hpp"

#include "anteiku/auth/crypto.hpp"

#include <format>

/**
 * Usings
 */
using anteiku::auth::hash_password;
using anteiku::auth::random_token;
using anteiku::auth::sha256_hex;
using anteiku::auth::verify_password;
using anteiku::auth::waste_password_check;
using anteiku::db::Database;
using anteiku::db::DatabaseError;
using anteiku::db::Row;
using anteiku::players::GameAccess;
using anteiku::players::Player;

/**
 * Constants
 */
constexpr std::size_t kTokenSize = 32;
constexpr const char *kSessionLifetime = "30 days";

constexpr std::string_view kAccessQuery = "SELECT g.id, COALESCE(a.enabled, false), COALESCE(m.mode, 'http'), "
                                          "COALESCE(m.delivery, 'reliable'), COALESCE(m.encryption, 'chacha20_poly1305'), "
                                          "COALESCE(m.key_exchange, 'tls'), COALESCE(m.limits::text, '{{}}') "
                                          "FROM games g "
                                          "LEFT JOIN game_auth_methods a ON a.game_id = g.id AND a.method = 'email_password' "
                                          "LEFT JOIN game_modules m ON m.game_id = g.id AND m.module = 'auth' "
                                          "WHERE {}";

namespace
{
    Player player_from(const Row &row)
    {
        return {*row[0], *row[1], *row[2]};
    }

    std::optional<GameAccess> access_from(const anteiku::db::Rows &rows)
    {
        if (rows.empty())
        {
            return std::nullopt;
        }

        const Row &row = rows.front();

        return GameAccess{*row[0], *row[1] == "t", *row[2], *row[3], *row[4], *row[5], *row[6]};
    }
} // namespace

/**
 * Get the game of a key
 */
std::optional<GameAccess> anteiku::players::find_access(Database &database, std::string_view api_key)
{
    return access_from(database.query(std::format(kAccessQuery, "g.api_key = $1"), {std::string(api_key)}));
}

/**
 * Get the same for a game that a session already knows
 */
std::optional<GameAccess> anteiku::players::find_access_by_id(Database &database, const std::string &game_id)
{
    return access_from(database.query(std::format(kAccessQuery, "g.id = $1"), {game_id}));
}

/**
 * Create a player of a game
 */
std::optional<Player> anteiku::players::create_player(Database &database, const std::string &game_id, const std::string &email,
                                                      const std::string &password)
{
    try
    {
        auto rows = database.query("INSERT INTO players (game_id, email, password_hash) VALUES ($1, $2, $3) "
                                   "RETURNING id, game_id, email",
                                   {game_id, email, hash_password(password)});

        return player_from(rows.front());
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
std::optional<Player> anteiku::players::verify_player(Database &database, const std::string &game_id, const std::string &email,
                                                      const std::string &password)
{
    auto rows = database.query("SELECT id, game_id, email, password_hash FROM players WHERE game_id = $1 AND email = $2",
                               {game_id, email});

    if (rows.empty())
    {
        waste_password_check(password);
        return std::nullopt;
    }

    if (!verify_password(password, *rows.front()[3]))
    {
        return std::nullopt;
    }

    return player_from(rows.front());
}

/**
 * Open a session
 */
std::string anteiku::players::create_session(Database &database, const std::string &player_id)
{
    std::string token = random_token(kTokenSize);

    database.query("INSERT INTO player_sessions (token_hash, player_id, expires_at) "
                   "VALUES ($1, $2, now() + $3::interval)",
                   {sha256_hex(token), player_id, kSessionLifetime});

    return token;
}

/**
 * Get the player of a token
 */
std::optional<Player> anteiku::players::session_player(Database &database, const std::string &game_id, std::string_view token)
{
    auto rows = database.query("SELECT p.id, p.game_id, p.email FROM player_sessions s "
                               "JOIN players p ON p.id = s.player_id "
                               "WHERE s.token_hash = $1 AND s.expires_at > now() AND p.game_id = $2",
                               {sha256_hex(token), game_id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    return player_from(rows.front());
}

/**
 * Close the session of a token
 */
void anteiku::players::delete_session(Database &database, const std::string &game_id, std::string_view token)
{
    database.query("DELETE FROM player_sessions s USING players p "
                   "WHERE s.player_id = p.id AND s.token_hash = $1 AND p.game_id = $2",
                   {sha256_hex(token), game_id});
}
