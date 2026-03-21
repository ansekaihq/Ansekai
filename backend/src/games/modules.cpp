#include "anteiku/games/modules.hpp"

#include "anteiku/players/players.hpp"

#include <algorithm>
#include <array>
#include <format>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::games::GameDetail;
using anteiku::games::ModuleConfig;

/**
 * Constants
 */
constexpr std::array<std::string_view, 4> kModules = {"auth", "data", "realtime", "plugins"};

// A lost login or save can't be fixed by the next message, so these modules only take the guarantees that always arrive
constexpr std::array<std::string_view, 2> kSafeDeliveries = {"reliable", "reliable_unordered"};

constexpr std::array<std::string_view, 1> kAuthMethods = {"email_password"};
constexpr std::array<std::string_view, 4> kModes = {"http", "websocket", "tcp", "udp"};
constexpr std::array<std::string_view, 6> kEncryptions = {"chacha20_poly1305", "aes_256_gcm",     "aes_128_gcm",
                                                         "aes_256_gcm_siv",   "aes_128_gcm_siv", "aria_256_gcm"};
constexpr std::array<std::string_view, 4> kKeyExchanges = {"tls", "ml_kem_512", "ml_kem_768", "ml_kem_1024"};

// Only the owner reaches a row, the same query answers for a game of someone else and for no game
constexpr const char *kOwnedGame = "SELECT 1 FROM games WHERE id = $1 AND owner_id = $2";

namespace
{
    bool owns_game(Database &database, const std::string &owner_id, const std::string &game_id)
    {
        return !database.query(kOwnedGame, {game_id, owner_id}).empty();
    }

    // A module that was never touched has no row, these are its defaults
    ModuleConfig module_config(Database &database, const std::string &game_id, const std::string &module)
    {
        auto rows = database.query("SELECT mode, delivery, encryption, key_exchange, limits::text, settings::text, sdk_access "
                                   "FROM game_modules WHERE game_id = $1 AND module = $2",
                                   {game_id, module});

        if (rows.empty())
        {
            return {"http", "reliable", "chacha20_poly1305", "tls", R"({"rules":[],"allow":[],"block":[]})", "{}", true};
        }

        const auto &row = rows.front();

        return {*row[0], *row[1], *row[2], *row[3], *row[4], *row[5], *row[6] == "t"};
    }
} // namespace

/**
 * Check a module against the list of modules
 */
bool anteiku::games::known_module(std::string_view module)
{
    return std::ranges::contains(kModules, module);
}

/**
 * Check a connection mode
 */
bool anteiku::games::known_mode(std::string_view mode)
{
    return std::ranges::contains(kModes, mode);
}

/**
 * Check an encryption method
 */
bool anteiku::games::known_encryption(std::string_view encryption)
{
    return std::ranges::contains(kEncryptions, encryption);
}

/**
 * Check a key exchange
 */
bool anteiku::games::known_key_exchange(std::string_view key_exchange)
{
    return std::ranges::contains(kKeyExchanges, key_exchange);
}

/**
 * Check a delivery guarantee that a module can ask for
 */
bool anteiku::games::allowed_delivery(std::string_view module, std::string_view delivery)
{
    return known_module(module) && std::ranges::contains(kSafeDeliveries, delivery);
}

/**
 * Check a sign in method of the auth module
 */
bool anteiku::games::known_auth_method(std::string_view method)
{
    return std::ranges::contains(kAuthMethods, method);
}

/**
 * Get a game of an account
 */
std::optional<GameDetail> anteiku::games::find_game(Database &database, const std::string &owner_id, const std::string &game_id)
{
    auto rows = database.query("SELECT g.id, g.name, g.genre, to_char(g.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), g.api_key, "
                               "COALESCE(a.enabled, false) "
                               "FROM games g "
                               "LEFT JOIN game_auth_methods a ON a.game_id = g.id AND a.method = 'email_password' "
                               "WHERE g.id = $1 AND g.owner_id = $2",
                               {game_id, owner_id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    const auto &row = rows.front();
    auto tokens = anteiku::players::token_settings(database, game_id);

    std::string public_key;

    for (unsigned char byte : tokens.keys.public_key)
    {
        public_key += std::format("{:02x}", byte);
    }

    return GameDetail{*row[0], *row[1], *row[2], *row[3], *row[4], module_config(database, game_id, "auth"), module_config(database, game_id, "data"), module_config(database, game_id, "realtime"), module_config(database, game_id, "plugins"),
                      tokens.type, tokens.days, public_key, *row[5] == "t"};
}

/**
 * Set the settings of a module
 */
bool anteiku::games::set_module(Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                                const std::string &mode, const std::string &delivery, const std::string &encryption, const std::string &key_exchange, bool sdk_access)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    database.query("INSERT INTO game_modules (game_id, module, mode, delivery, encryption, key_exchange, sdk_access) VALUES ($1, $2, $3, $4, $5, $6, $7) "
                   "ON CONFLICT (game_id, module) DO UPDATE SET mode = EXCLUDED.mode, delivery = EXCLUDED.delivery, "
                   "encryption = EXCLUDED.encryption, key_exchange = EXCLUDED.key_exchange, sdk_access = EXCLUDED.sdk_access",
                   {game_id, module, mode, delivery, encryption, key_exchange, sdk_access ? "true" : "false"});

    return true;
}

/**
 * Set the rate limit rules and IP lists of a module
 */
bool anteiku::games::set_module_limits(Database &database, const std::string &owner_id, const std::string &game_id,
                                       const std::string &module, const std::string &limits)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    database.query("INSERT INTO game_modules (game_id, module, limits) VALUES ($1, $2, $3::jsonb) "
                   "ON CONFLICT (game_id, module) DO UPDATE SET limits = EXCLUDED.limits",
                   {game_id, module, limits});

    return true;
}

/**
 * Set what only this module has
 */
bool anteiku::games::set_module_settings(Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                                         const std::string &settings)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    database.query("INSERT INTO game_modules (game_id, module, settings) VALUES ($1, $2, $3::jsonb) "
                   "ON CONFLICT (game_id, module) DO UPDATE SET settings = EXCLUDED.settings",
                   {game_id, module, settings});

    return true;
}

/**
 * Set how the tokens of a game work
 */
bool anteiku::games::set_token_settings(Database &database, const std::string &owner_id, const std::string &game_id, const std::string &type, int days)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    anteiku::players::set_token_settings(database, game_id, type, days);

    return true;
}

/**
 * Turn a sign in method on or off
 */
bool anteiku::games::set_auth_method(Database &database, const std::string &owner_id, const std::string &game_id,
                                     const std::string &method, bool enabled)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    database.query("INSERT INTO game_auth_methods (game_id, method, enabled) VALUES ($1, $2, $3) "
                   "ON CONFLICT (game_id, method) DO UPDATE SET enabled = EXCLUDED.enabled",
                   {game_id, method, enabled ? "true" : "false"});

    return true;
}
