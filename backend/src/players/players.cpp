#include "ansekai/players/players.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/usage/cpu.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <mutex>
#include <ranges>
#include <shared_mutex>
#include <unordered_map>

/**
 * Usings
 */
using ansekai::auth::hash_password;
using ansekai::auth::random_token;
using ansekai::auth::sha256_hex;
using ansekai::auth::verify_password;
using ansekai::auth::waste_password_check;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::players::GameAccess;
using ansekai::players::GoogleAccount;
using ansekai::players::NewSession;
using ansekai::players::Player;
using ansekai::players::PlayerPage;
using ansekai::players::SessionState;
using ansekai::players::TokenCheck;
using ansekai::players::TokenKeys;
using ansekai::players::TokenSettings;

/**
 * Constants
 */
#define ANSEKAI_ISO_TIME(column) "to_char(" column " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

constexpr std::size_t kTokenSize = 32;
constexpr std::size_t kMaxCheckedKeys = 10000;
constexpr std::size_t kSessionIdSize = 16;
constexpr int64_t kSecondsInDay = 24 * 60 * 60;
constexpr const char *kExpiredLife = "30 days";
constexpr std::size_t kGuestBatch = 25; // Guests deleted in one statement: with full saves each takes a while, and every write of their game waits for it
constexpr std::chrono::seconds kGuestTime(3); // A sweep ends after this and goes on a moment later, other work waits behind it

// Guests of a game with cleanup on that nobody saw for its days, counted from when the game last stopped too
#define ANSEKAI_IDLE_GUEST(days) "p.email IS NULL AND GREATEST(p.last_seen_at, p.created_at, t.guests_from) < now() - make_interval(days => " days ")"

constexpr std::string_view kAccessQuery = "SELECT g.id, COALESCE(a.enabled, false), COALESCE(m.mode, 'http'), "
                                          "COALESCE(m.delivery, 'reliable'), COALESCE(m.encryption, 'chacha20_poly1305'), "
                                          "COALESCE(m.key_exchange, 'tls'), COALESCE(m.limits::text, '{{}}'), COALESCE(m.sdk_access, true), COALESCE(m.settings::text, '{{}}'), "
                                          "COALESCE(m.exclusive_from <= now(), false), ('web' = ANY(g.sdks) OR 'unity-webgl' = ANY(g.sdks)), " ANSEKAI_GAME_STOPPED("g", "u") ", COALESCE(guest.enabled, false), "
                                          "array_to_string(COALESCE(m.browser_modes, '{{webtransport,websocket}}'), ','), array_to_string(g.sdks, ','), "
                                          "COALESCE(google.enabled, false), array_to_string(COALESCE(google.client_ids, '{{}}'), ','), g.owner_id "
                                          "FROM games g JOIN users u ON u.id = g.owner_id "
                                          "LEFT JOIN game_auth_methods a ON a.game_id = g.id AND a.method = 'email_password' "
                                          "LEFT JOIN game_auth_methods guest ON guest.game_id = g.id AND guest.method = 'guest' "
                                          "LEFT JOIN game_auth_methods google ON google.game_id = g.id AND google.method = 'google' "
                                          "LEFT JOIN game_modules m ON m.game_id = g.id AND m.module = $2 "
                                          "WHERE {}";

namespace
{
    // Keys that opened a game here lately, with the game
    std::shared_mutex checked_mutex;
    std::unordered_map<std::string, std::string> checked_keys;

// The columns player_from reads, in its order
#define ANSEKAI_PLAYER "id, game_id, email, email_verified_at IS NOT NULL, access_epoch"

    Player player_from(const Row &row)
    {
        // A guest has no email
        return {*row[0], *row[1], row[2].value_or(""), !row[2].has_value(), *row[3] == "t", std::stoll(*row[4])};
    }

    std::string to_hex(std::string_view data)
    {
        std::string text;

        for (unsigned char byte : data)
        {
            text += std::format("{:02x}", byte);
        }

        return text;
    }

    std::string from_hex(const std::string &text)
    {
        std::string data;

        for (std::size_t index = 0; index < text.size(); index += 2)
        {
            data.push_back(static_cast<char>(std::stoi(text.substr(index, 2), nullptr, 16)));
        }

        return data;
    }

    std::optional<GameAccess> access_from(const ansekai::db::Rows &rows, const std::string &module)
    {
        if (rows.empty())
        {
            return std::nullopt;
        }

        const Row &row = rows.front();

        // Work that learns its game from a key is counted for that game from now on
        ansekai::usage::cpu::charge(*row[0]);

        GameAccess access{*row[0], *row[1] == "t", *row[2], *row[3], *row[4], *row[5], *row[6], *row[7] == "t", module, *row[8], *row[9] == "t", *row[10] == "t", *row[11] == "t"};

        access.guest = *row[12] == "t";
        access.browser_modes.clear();

        for (auto part : std::views::split(*row[13], ','))
        {
            access.browser_modes.emplace_back(std::string_view(part));
        }

        for (auto part : std::views::split(*row[14], ','))
        {
            access.sdks.emplace_back(std::string_view(part));
        }

        access.google = *row[15] == "t";
        access.account = *row[17];

        for (auto part : std::views::split(*row[16], ','))
        {
            access.google_clients.emplace_back(std::string_view(part));
        }

        return access;
    }

    // Delete players of a game. Every write of their data takes the counters of the game first and the player after, so this does too.
    // The condition names a player p, its value is $2
    ansekai::db::Rows delete_rows(Database &database, const std::string &game_id, const std::string &condition, const std::string &value)
    {
        auto rows = ansekai::db::again_on_deadlock([&]
        {
            Transaction transaction(database);

            ansekai::data::line_up(database, game_id, "");

            // The links below the mails it got know its email, they go with it
            auto gone = database.query("WITH gone AS (DELETE FROM players p WHERE p.game_id = $1 AND " + condition + " RETURNING p.id, p.game_id), "
                                       "links AS (DELETE FROM mail_links l USING gone WHERE l.player_id = gone.id) SELECT id, game_id FROM gone",
                                       {game_id, value});

            transaction.commit();

            return gone;
        });

        // Everything of a player in the database goes with the row, the cache knows no rows
        for (const Row &row : rows)
        {
            ansekai::cache::drop_player(*row[1], *row[0]);
        }

        return rows;
    }
} // namespace

/**
 * Get the game of a key
 */
std::optional<GameAccess> ansekai::players::find_access(Database &database, std::string_view api_key, const std::string &module)
{
    // No key has letters outside of ASCII, and the database refuses a text that isn't one instead of finding nothing
    if (std::ranges::any_of(api_key, [](char sign) { return static_cast<unsigned char>(sign) > 126; }))
    {
        return std::nullopt;
    }

    auto access = access_from(database.query(std::format(kAccessQuery, "g.api_key = $1"), {std::string(api_key), module}), module);
    std::unique_lock lock(checked_mutex);

    if (!access)
    {
        checked_keys.erase(std::string(api_key));
        return access;
    }

    if (checked_keys.size() >= kMaxCheckedKeys && !checked_keys.contains(std::string(api_key)))
    {
        checked_keys.erase(checked_keys.begin());
    }

    checked_keys.insert_or_assign(std::string(api_key), access->game_id);

    return access;
}

/**
 * The game of a key that was checked here lately
 */
std::string ansekai::players::game_of_key(std::string_view api_key)
{
    std::shared_lock lock(checked_mutex);
    auto found = checked_keys.find(std::string(api_key));

    return found == checked_keys.end() ? "" : found->second;
}

/**
 * Whose game it is
 */
std::string ansekai::players::account_of(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT owner_id FROM games WHERE id = $1", {ansekai::db::id(game_id)});

    return rows.empty() ? std::string() : *rows.front()[0];
}

/**
 * Get the same for a game that a session already knows
 */
std::optional<GameAccess> ansekai::players::find_access_by_id(Database &database, const std::string &game_id, const std::string &module)
{
    return access_from(database.query(std::format(kAccessQuery, "g.id = $1::uuid"), {game_id, module}), module);
}

/**
 * Create a player of a game
 */
std::optional<Player> ansekai::players::create_player(Database &database, const std::string &game_id, const std::string &email,
                                                      const std::string &password)
{
    try
    {
        auto rows = database.query("INSERT INTO players (game_id, email, password_hash) VALUES ($1, $2, $3) "
                                   "RETURNING " ANSEKAI_PLAYER,
                                   {game_id, email, hash_password(password, game_id)});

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
 * Create a guest of a game
 */
Player ansekai::players::create_guest(Database &database, const std::string &game_id)
{
    return player_from(database.query("INSERT INTO players (game_id) VALUES ($1) RETURNING " ANSEKAI_PLAYER, {game_id}).front());
}

/**
 * Give a guest an email and a password
 */
ansekai::players::Upgrade ansekai::players::upgrade_guest(Database &database, const std::string &game_id, const std::string &player_id, const std::string &email,
                                                          const std::string &password, Player &player)
{
    try
    {
        auto rows = database.query("UPDATE players SET email = $3, password_hash = $4 WHERE id = $1 AND game_id = $2 AND email IS NULL RETURNING " ANSEKAI_PLAYER,
                                   {player_id, game_id, email, hash_password(password, game_id)});

        if (rows.empty())
        {
            return Upgrade::NotGuest;
        }

        player = player_from(rows.front());

        return Upgrade::Done;
    }
    catch (const DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return Upgrade::EmailTaken;
        }

        throw;
    }
}

/**
 * Sign in with a Google account
 */
std::optional<Player> ansekai::players::google_player(Database &database, const std::string &game_id, const GoogleAccount &account, bool &created)
{
    created = false;

    // Two first sign ins of one account can race, the one that loses finds the row of the other
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        // It proves the address again when it still is the one of the player
        auto rows = database.query("SELECT " ANSEKAI_PLAYER " FROM players WHERE game_id = $1 AND google_id = $2", {game_id, account.id});

        if (!rows.empty())
        {
            Player player = player_from(rows.front());

            if (account.authority && player.email == account.email && !sure_of(database, player.id))
            {
                player.verified = !database.query("UPDATE players SET email_verified_at = now(), email_sure_at = now() WHERE id = $1 AND email = $2 RETURNING 1", {player.id, account.email}).empty();
            }

            return player;
        }

        // Google checked the email, a registration never did: anyone could have registered the address of another person first and kept its password.
        // The player is the owner of the address now, so the password of the registration stops working and every way it opened is closed.
        // An address the player proved with a code is taken by nobody but the authority for it: other Google accounts may carry an address they had once
        {
            Transaction transaction(database);

            rows = database.query("UPDATE players SET google_id = $3, password_hash = NULL, email_verified_at = CASE WHEN $4::boolean THEN COALESCE(email_verified_at, now()) ELSE email_verified_at END, "
                                  "email_sure_at = CASE WHEN $4::boolean THEN COALESCE(email_sure_at, now()) ELSE email_sure_at END "
                                  "WHERE game_id = $1 AND email = $2 AND google_id IS NULL AND (email_verified_at IS NULL OR $4::boolean) RETURNING id",
                                  {game_id, account.email, account.id, account.authority ? "t" : "f"});

            if (!rows.empty())
            {
                std::string id = *rows.front()[0];

                close_access(database, id);
                rows = database.query("SELECT " ANSEKAI_PLAYER " FROM players WHERE id = $1", {id});
                transaction.commit();

                return player_from(rows.front());
            }
        }

        try
        {
            rows = database.query("INSERT INTO players (game_id, email, google_id, email_verified_at, email_sure_at) VALUES ($1, $2, $3, CASE WHEN $4::boolean THEN now() END, CASE WHEN $4::boolean THEN now() END) RETURNING " ANSEKAI_PLAYER,
                                  {game_id, account.email, account.id, account.authority ? "t" : "f"});
            created = true;

            return player_from(rows.front());
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }
        }
    }

    return std::nullopt;
}

/**
 * Give a guest a Google account
 */
ansekai::players::Upgrade ansekai::players::upgrade_guest_google(Database &database, const std::string &game_id, const std::string &player_id,
                                                                 const GoogleAccount &account, Player &player)
{
    try
    {
        auto rows = database.query("UPDATE players SET email = $3, google_id = $4, email_verified_at = CASE WHEN $5::boolean THEN now() END, email_sure_at = CASE WHEN $5::boolean THEN now() END "
                                   "WHERE id = $1 AND game_id = $2 AND email IS NULL RETURNING " ANSEKAI_PLAYER,
                                   {player_id, game_id, account.email, account.id, account.authority ? "t" : "f"});

        if (rows.empty())
        {
            return Upgrade::NotGuest;
        }

        player = player_from(rows.front());

        return Upgrade::Done;
    }
    catch (const DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return Upgrade::EmailTaken;
        }

        throw;
    }
}

/**
 * Did a mail of ours or Google prove the address
 */
bool ansekai::players::sure_of(Database &database, const std::string &player_id)
{
    auto rows = database.query("SELECT 1 FROM players WHERE id = $1 AND email_sure_at IS NOT NULL", {player_id});

    return !rows.empty();
}

/**
 * Check a password
 */
std::optional<Player> ansekai::players::verify_player(Database &database, const std::string &game_id, const std::string &email,
                                                      const std::string &password)
{
    // The number of the account comes with the hash: a new password that is set while this one is checked closes the session it would open
    auto rows = database.query("SELECT " ANSEKAI_PLAYER ", password_hash FROM players WHERE game_id = $1 AND email = $2",
                               {game_id, email});

    // A player of Google has no password, the check costs the same so the time doesn't tell
    if (rows.empty() || !rows.front()[5] || rows.front()[5]->empty())
    {
        waste_password_check(password, game_id);
        return std::nullopt;
    }

    if (!verify_password(password, *rows.front()[5], game_id))
    {
        return std::nullopt;
    }

    return player_from(rows.front());
}

/**
 * Get the token settings of a game
 */
TokenSettings ansekai::players::token_settings(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT type, days, secret, private_key, public_key, guest_days FROM game_tokens WHERE game_id = $1", {game_id});

    if (rows.empty())
    {
        TokenKeys keys = make_token_keys();

        // Two first calls can race, the row of the winner is the one that counts
        database.query("INSERT INTO game_tokens (game_id, secret, private_key, public_key) VALUES ($1, $2, $3, $4) "
                       "ON CONFLICT (game_id) DO NOTHING",
                       {game_id, to_hex(keys.secret), to_hex(keys.private_key), to_hex(keys.public_key)});

        rows = database.query("SELECT type, days, secret, private_key, public_key, guest_days FROM game_tokens WHERE game_id = $1", {game_id});
    }

    const Row &row = rows.front();

    return {*row[0], std::stoi(*row[1]), {from_hex(*row[2]), from_hex(*row[3]), from_hex(*row[4])}, std::stoi(*row[5])};
}

/**
 * Delete the guests not seen for this many days
 */
void ansekai::players::set_guest_days(Database &database, const std::string &game_id, int days)
{
    token_settings(database, game_id);

    database.query("UPDATE game_tokens SET guest_days = $1 WHERE game_id = $2", {std::to_string(days), game_id});
}

/**
 * Count the guests a cleanup would delete now
 */
int ansekai::players::count_idle_guests(Database &database, const std::string &game_id, int days)
{
    token_settings(database, game_id);

    auto rows = database.query("SELECT count(*) FROM players p JOIN game_tokens t ON t.game_id = p.game_id "
                               "WHERE p.game_id = $1 AND " ANSEKAI_IDLE_GUEST("$2::int"),
                               {game_id, std::to_string(days)});

    return std::stoi(*rows.front()[0]);
}

/**
 * Delete the guests nobody saw for the days of their game
 */
bool ansekai::players::delete_idle_guests(Database &database)
{
    // A stopped game keeps its guests: nobody could see them, their days start again when it comes back
    database.query("UPDATE game_tokens t SET guests_from = now() FROM games g JOIN users u ON u.id = g.owner_id "
                   "WHERE g.id = t.game_id AND t.guest_days > 0 AND " ANSEKAI_GAME_STOPPED("g", "u"));

    auto games = database.query("SELECT t.game_id FROM game_tokens t WHERE t.guest_days > 0 AND EXISTS (SELECT 1 FROM players p WHERE p.game_id = t.game_id AND " ANSEKAI_IDLE_GUEST(
        "t.guest_days") ") ORDER BY random()");
    auto until = std::chrono::steady_clock::now() + kGuestTime;

    // Sessions, saves, files and seats in rooms go with the row, the triggers give the bytes back to the plan
    for (const Row &game : games)
    {
        try
        {
            // The last batch of a game is smaller, or empty when all of them came back at this moment
            for (std::size_t gone = kGuestBatch; gone == kGuestBatch;)
            {
                if (std::chrono::steady_clock::now() >= until)
                {
                    return false;
                }

                gone = delete_rows(database, *game[0], "p.id IN (SELECT p.id FROM game_tokens t JOIN players p ON p.game_id = t.game_id "
                                                       "WHERE t.game_id = $1 AND t.guest_days > 0 AND " ANSEKAI_IDLE_GUEST("t.guest_days") " LIMIT $2)",
                                   std::to_string(kGuestBatch))
                           .size();
            }
        }
        catch (const DatabaseError &error)
        {
            // One game that fails keeps its guests until the next sweep, the others don't wait for it. Without the database there is nothing to go on with
            if (error.unavailable())
            {
                throw;
            }

            std::cerr << "the guests of the game " << *game[0] << " stay for now: " << error.what() << std::endl;
        }
    }

    return true;
}

/**
 * Set the type and the life of new tokens
 */
void ansekai::players::set_token_settings(Database &database, const std::string &game_id, const std::string &type, int days)
{
    token_settings(database, game_id);

    database.query("UPDATE game_tokens SET type = $1, days = $2 WHERE game_id = $3", {type, std::to_string(days), game_id});
}

/**
 * Get a page of the players of a game
 */
PlayerPage ansekai::players::list_players(Database &database, const std::string &game_id, const std::string &search, int offset, int limit)
{
    // The words of a search are text, % and _ must not act as patterns
    std::string pattern = "%";

    for (char letter : search)
    {
        if (letter == '%' || letter == '_' || letter == '\\')
        {
            pattern += '\\';
        }

        pattern += letter;
    }

    pattern += '%';

    PlayerPage page;

    // A guest has no email, an empty search still finds it
    page.total = std::stoi(*database.query("SELECT count(*) FROM players WHERE game_id = $1 AND COALESCE(email, '') ILIKE $2", {game_id, pattern}).front()[0]);

    auto stats = database.query("SELECT count(*), count(*) FILTER (WHERE p.created_at > now() - interval '7 days'), "
                                "count(*) FILTER (WHERE EXISTS (SELECT 1 FROM player_sessions s WHERE s.player_id = p.id AND (s.expires_at IS NULL OR s.expires_at > now()))) "
                                "FROM players p WHERE p.game_id = $1",
                                {game_id});

    page.all_players = std::stoi(*stats.front()[0]);
    page.new_this_week = std::stoi(*stats.front()[1]);
    page.signed_in = std::stoi(*stats.front()[2]);

    auto rows = database.query("SELECT p.id, p.email, " ANSEKAI_ISO_TIME("p.created_at") ", " ANSEKAI_ISO_TIME("p.last_sign_in_at") ", "
                               "(SELECT count(*) FROM player_sessions s WHERE s.player_id = p.id AND (s.expires_at IS NULL OR s.expires_at > now())), p.google_id IS NOT NULL, p.email_verified_at IS NOT NULL "
                               "FROM players p WHERE p.game_id = $1 AND COALESCE(p.email, '') ILIKE $2 "
                               "ORDER BY p.created_at DESC, p.id LIMIT $3 OFFSET $4",
                               {game_id, pattern, std::to_string(limit), std::to_string(offset)});

    for (const Row &row : rows)
    {
        page.players.push_back({*row[0], row[1].value_or(""), *row[5] == "t", *row[2], row[3].value_or(""), std::stoi(*row[4]), *row[6] == "t"});
    }

    return page;
}

/**
 * Delete a player and all sessions
 */
bool ansekai::players::delete_player(Database &database, const std::string &game_id, const std::string &player_id)
{
    return !delete_rows(database, game_id, "p.id = $2", player_id).empty();
}

/**
 * Close all sessions of a player
 */
bool ansekai::players::reset_sessions(Database &database, const std::string &game_id, const std::string &player_id)
{
    Transaction transaction(database);

    if (database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player_id, game_id}).empty())
    {
        return false;
    }

    close_access(database, player_id);
    transaction.commit();

    return true;
}

/**
 * Close every way into an account
 */
void ansekai::players::close_access(Database &database, const std::string &player_id, std::string_view keep_token)
{
    // The number first: a sign in on its way holds the row for reading, so its session is there to be deleted or it finds the new number and opens none
    database.query("UPDATE players SET access_epoch = access_epoch + 1 WHERE id = $1", {player_id});
    database.query("DELETE FROM player_sessions WHERE player_id = $1 AND token_hash <> $2", {player_id, keep_token.empty() ? "" : sha256_hex(keep_token)});
    // Closed and not deleted, the mails of a day are counted from them. The time they were made is over for every request that knows one
    database.query("UPDATE player_codes SET expires_at = created_at WHERE player_id = $1 AND expires_at > created_at", {player_id});
}

/**
 * The player with an address
 */
std::optional<Player> ansekai::players::player_by_email(Database &database, const std::string &game_id, const std::string &email)
{
    auto rows = database.query("SELECT " ANSEKAI_PLAYER " FROM players WHERE game_id = $1 AND email = $2", {game_id, email});

    return rows.empty() ? std::nullopt : std::optional(player_from(rows.front()));
}

/**
 * Does a player have a password
 */
bool ansekai::players::has_password(Database &database, const std::string &player_id)
{
    return !database.query("SELECT 1 FROM players WHERE id = $1 AND password_hash <> ''", {player_id}).empty();
}

/**
 * Put a player on another address
 */
ansekai::players::Upgrade ansekai::players::set_email(Database &database, const std::string &game_id, const std::string &player_id, const std::string &email)
{
    try
    {
        Transaction transaction(database);

        // The Google account goes too: whoever took the account over may have linked one, and it would open it again and again. An account that only had Google
        // gets a new password with a code to the new address, or from the developer
        if (database.query("UPDATE players SET email = $3, email_verified_at = NULL, email_sure_at = NULL, google_id = NULL, password_hash = COALESCE(password_hash, '') WHERE id = $1 AND game_id = $2 "
                           "AND email IS NOT NULL RETURNING 1",
                           {player_id, game_id, email})
                .empty())
        {
            return Upgrade::NotGuest;
        }

        close_access(database, player_id);
        transaction.commit();

        return Upgrade::Done;
    }
    catch (const DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return Upgrade::EmailTaken;
        }

        throw;
    }
}

/**
 * Set a new password and close all sessions
 */
bool ansekai::players::reset_password(Database &database, const std::string &game_id, const std::string &player_id, const std::string &password)
{
    std::string hash = hash_password(password, game_id);

    Transaction transaction(database);

    // A guest has no email to sign in with, a password alone would be of no use
    if (database.query("UPDATE players SET password_hash = $1 WHERE id = $2 AND game_id = $3 AND email IS NOT NULL RETURNING id", {hash, player_id, game_id}).empty())
    {
        return false;
    }

    close_access(database, player_id);
    transaction.commit();

    return true;
}

/**
 * Open a session in the way that the game chose
 */
std::optional<NewSession> ansekai::players::create_session(Database &database, const Player &player)
{
    TokenSettings settings = token_settings(database, player.game_id);

    auto now = std::chrono::system_clock::now();
    int64_t issued = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    int64_t expires = settings.days == 0 ? 0 : issued + int64_t(settings.days) * kSecondsInDay;

    std::string token = settings.type == "opaque" ? random_token(kTokenSize)
                                                  : issue_token(settings.type, settings.keys, {player.game_id, player.id, random_token(kSessionIdSize), issued, expires});

    // Old sessions stay a while, so a late client hears expired and not unknown
    database.query("DELETE FROM player_sessions WHERE player_id = $1 AND expires_at < now() - $2::interval", {player.id, kExpiredLife});

    // Only while the account still opens with what was checked. The share of the row makes a change of it wait until this session is there to be closed
    auto rows = database.query("WITH open AS (SELECT id FROM players WHERE id = $2 AND access_epoch = $4::bigint FOR SHARE) "
                               "INSERT INTO player_sessions (token_hash, player_id, expires_at) SELECT $1, id, to_timestamp($3) FROM open "
                               "RETURNING to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
                               {sha256_hex(token), player.id, expires == 0 ? std::nullopt : ansekai::db::Value(std::to_string(expires)), std::to_string(player.access_epoch)});

    if (rows.empty())
    {
        return std::nullopt;
    }

    database.query("UPDATE players SET last_sign_in_at = now(), last_seen_at = now() WHERE id = $1", {player.id});

    return NewSession{token, rows.front()[0]};
}

/**
 * Get the state of a token
 */
SessionState ansekai::players::session_player(Database &database, const std::string &game_id, std::string_view token, Player &player)
{
    if (token.empty())
    {
        return SessionState::Missing;
    }

    if (signed_token(token))
    {
        auto now = std::chrono::system_clock::now();
        int64_t seconds = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();

        // A forged token stops here, without a query and without learning anything
        TokenCheck check = check_token(token, token_settings(database, game_id).keys, game_id, seconds);

        if (check == TokenCheck::Invalid)
        {
            return SessionState::Missing;
        }

        if (check == TokenCheck::Expired)
        {
            return SessionState::Expired;
        }
    }

    auto rows = database.query("SELECT p.id, p.game_id, p.email, p.email_verified_at IS NOT NULL, p.access_epoch, s.expires_at IS NULL OR s.expires_at > now(), "
                               "p.last_seen_at IS NULL OR p.last_seen_at < now() - interval '1 day' FROM player_sessions s "
                               "JOIN players p ON p.id = s.player_id "
                               "WHERE s.token_hash = $1 AND p.game_id = $2",
                               {sha256_hex(token), game_id});

    if (rows.empty())
    {
        return SessionState::Missing;
    }

    if (*rows.front()[5] != "t")
    {
        return SessionState::Expired;
    }

    player = player_from(rows.front());

    // Seen once a day is enough for a cleanup counted in days, and it keeps a write off every call
    if (*rows.front()[6] == "t")
    {
        database.query("UPDATE players SET last_seen_at = now() WHERE id = $1", {player.id});
    }

    return SessionState::Active;
}

/**
 * Close the session of a token
 */
void ansekai::players::delete_session(Database &database, const std::string &game_id, std::string_view token)
{
    database.query("DELETE FROM player_sessions s USING players p "
                   "WHERE s.player_id = p.id AND s.token_hash = $1 AND p.game_id = $2",
                   {sha256_hex(token), game_id});
}
