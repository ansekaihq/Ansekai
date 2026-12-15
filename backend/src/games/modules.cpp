#include "ansekai/games/modules.hpp"

#include "ansekai/players/players.hpp"

#include <algorithm>
#include <cctype>
#include <array>
#include <ranges>
#include <format>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::games::GameDetail;
using ansekai::games::ModuleConfig;

/**
 * Constants
 */
constexpr std::array<std::string_view, 7> kModules = {"auth", "data", "realtime", "plugins", "storage", "cache", "content"};

// A lost login or save can't be fixed by the next message, so these modules only take the guarantees that always arrive
constexpr std::array<std::string_view, 2> kSafeDeliveries = {"reliable", "reliable_unordered"};

constexpr std::array<std::string_view, 3> kAuthMethods = {"email_password", "google", "guest"};
// Only the SDKs that exist can be turned on, Unreal comes later
// The native SDK follows the connection of a module from its first answer, only the Web SDK keeps HTTP open
constexpr std::array<std::string_view, 5> kSdks = {"web", "native", "godot", "unity", "unity-webgl"};
// The plugins of engines say their name in every call, one that the owner turned off is refused; a WebGL build of Unity runs in a browser and is its own SDK
// that says unity-webgl in a header of every HTTP call, the Web SDK of the page says nothing
constexpr std::array<std::string_view, 3> kEngineSdks = {"godot", "unity", "unity-webgl"};
constexpr std::array<std::string_view, 5> kModes = {"http", "websocket", "webtransport", "tcp", "udp"};
constexpr std::array<std::string_view, 6> kEncryptions = {"chacha20_poly1305", "aes_256_gcm",     "aes_128_gcm",
                                                         "aes_256_gcm_siv",   "aes_128_gcm_siv", "aria_256_gcm"};
constexpr std::array<std::string_view, 4> kKeyExchanges = {"tls", "ml_kem_512", "ml_kem_768", "ml_kem_1024"};

// Only the owner reaches a row, the same query answers for a game of someone else and for no game
constexpr const char *kOwnedGame = "SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL"; // A deleted game has no panel

namespace
{
    bool owns_game(Database &database, const std::string &owner_id, const std::string &game_id)
    {
        return !database.query(kOwnedGame, {game_id, owner_id}).empty();
    }

    // A list the database gave as text with commas
    std::vector<std::string> list_of(const std::string &text)
    {
        std::vector<std::string> items;

        for (auto part : std::views::split(text, ','))
        {
            if (!std::string_view(part).empty())
            {
                items.emplace_back(std::string_view(part));
            }
        }

        return items;
    }

    std::string array_of(const std::vector<std::string> &items)
    {
        std::string list = "{";

        for (const std::string &item : items)
        {
            list += (list.size() > 1 ? "," : "") + item;
        }

        return list + "}";
    }

    // A module that was never touched has no row, these are its defaults
    ModuleConfig module_config(Database &database, const std::string &game_id, const std::string &module)
    {
        auto rows = database.query("SELECT mode, delivery, encryption, key_exchange, limits::text, settings::text, sdk_access, COALESCE(exclusive_from <= now(), false), "
                                   "COALESCE(to_char(exclusive_from AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), array_to_string(browser_modes, ',') "
                                   "FROM game_modules WHERE game_id = $1 AND module = $2",
                                   {game_id, module});

        if (rows.empty())
        {
            return {"http", "reliable", "chacha20_poly1305", "tls", R"({"rules":[],"allow":[],"block":[]})", "{}", true, false, ""};
        }

        const auto &row = rows.front();

        return {*row[0], *row[1], *row[2], *row[3], *row[4], *row[5], *row[6] == "t", *row[7] == "t", *row[8], list_of(*row[9])};
    }
} // namespace

/**
 * Check a module against the list of modules
 */
bool ansekai::games::known_module(std::string_view module)
{
    return std::ranges::contains(kModules, module);
}

/**
 * A module that only answers over HTTP
 */
bool ansekai::games::http_only(std::string_view module)
{
    return module == "content";
}

/**
 * Check a connection mode
 */
bool ansekai::games::known_mode(std::string_view mode)
{
    return std::ranges::contains(kModes, mode);
}

/**
 * Check a connection for a module
 */
bool ansekai::games::allowed_mode(std::string_view module, std::string_view mode)
{
    // Content is one request at the start of a game that HTTP caches with its etag, no other connection carries that
    if (http_only(module))
    {
        return mode == "http";
    }

    return known_mode(mode) && (module != "storage" || (mode != "tcp" && mode != "udp"));
}

/**
 * Check an encryption method
 */
bool ansekai::games::known_encryption(std::string_view encryption)
{
    return std::ranges::contains(kEncryptions, encryption);
}

/**
 * Check a key exchange
 */
bool ansekai::games::known_key_exchange(std::string_view key_exchange)
{
    return std::ranges::contains(kKeyExchanges, key_exchange);
}

/**
 * Read what browsers take for TCP or UDP
 */
std::vector<std::string> ansekai::games::browser_modes_of(const std::vector<std::string> &modes)
{
    bool webtransport = std::ranges::contains(modes, "webtransport");
    bool websocket = std::ranges::contains(modes, "websocket");

    if (modes.empty() || modes.size() > 2 || std::ranges::count(modes, "webtransport") > 1 || std::ranges::count(modes, "websocket") > 1 ||
        static_cast<std::size_t>(webtransport) + static_cast<std::size_t>(websocket) != modes.size())
    {
        return {};
    }

    // WebTransport goes first, a network that blocks UDP still has the WebSocket
    std::vector<std::string> ordered;

    if (webtransport)
    {
        ordered.emplace_back("webtransport");
    }

    if (websocket)
    {
        ordered.emplace_back("websocket");
    }

    return ordered;
}

/**
 * Check a delivery guarantee that a module can ask for
 */
bool ansekai::games::allowed_delivery(std::string_view module, std::string_view delivery)
{
    return (known_module(module) || plugin_key(module)) && std::ranges::contains(kSafeDeliveries, delivery);
}

/**
 * Is this the key of the own settings of a plugin
 */
bool ansekai::games::plugin_key(std::string_view module)
{
    constexpr std::string_view prefix = "plugin:";

    if (!module.starts_with(prefix) || module.size() != prefix.size() + 36)
    {
        return false;
    }

    std::string_view id = module.substr(prefix.size());

    for (std::size_t index = 0; index < id.size(); index++)
    {
        bool dash = index == 8 || index == 13 || index == 18 || index == 23;

        if (dash ? id[index] != '-' : !std::isxdigit(static_cast<unsigned char>(id[index])))
        {
            return false;
        }
    }

    return true;
}

/**
 * Does the game have this module
 */
bool ansekai::games::module_in_game(Database &database, const std::string &game_id, const std::string &module)
{
    if (known_module(module))
    {
        return true;
    }

    return plugin_key(module) && !database.query("SELECT 1 FROM plugins WHERE id = $1::uuid AND game_id = $2 AND own_settings", {module.substr(7), game_id}).empty();
}

/**
 * Get the settings of a module
 */
ModuleConfig ansekai::games::find_module(Database &database, const std::string &game_id, const std::string &module)
{
    return module_config(database, game_id, module);
}

/**
 * Check a sign in method of the auth module
 */
bool ansekai::games::known_auth_method(std::string_view method)
{
    return std::ranges::contains(kAuthMethods, method);
}

/**
 * Get a game of an account
 */
std::optional<GameDetail> ansekai::games::find_game(Database &database, const std::string &owner_id, const std::string &game_id)
{
    auto rows = database.query("SELECT g.id, g.name, to_char(g.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), g.api_key, "
                               "COALESCE(a.enabled, false), array_to_string(g.sdks, ','), COALESCE(guest.enabled, false), "
                               "COALESCE(google.enabled, false), array_to_string(COALESCE(google.client_ids, '{}'), ',') "
                               "FROM games g "
                               "LEFT JOIN game_auth_methods a ON a.game_id = g.id AND a.method = 'email_password' "
                               "LEFT JOIN game_auth_methods guest ON guest.game_id = g.id AND guest.method = 'guest' "
                               "LEFT JOIN game_auth_methods google ON google.game_id = g.id AND google.method = 'google' "
                               "WHERE g.id = $1 AND g.owner_id = $2 AND g.deleted_at IS NULL",
                               {game_id, owner_id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    const auto &row = rows.front();
    auto tokens = ansekai::players::token_settings(database, game_id);

    std::string public_key;

    for (unsigned char byte : tokens.keys.public_key)
    {
        public_key += std::format("{:02x}", byte);
    }

    return GameDetail{*row[0], *row[1], *row[2], *row[3], module_config(database, game_id, "auth"), module_config(database, game_id, "data"), module_config(database, game_id, "realtime"), module_config(database, game_id, "plugins"), module_config(database, game_id, "storage"), module_config(database, game_id, "cache"), module_config(database, game_id, "content"),
                      tokens.type, tokens.days, public_key, *row[4] == "t", list_of(*row[5]), *row[6] == "t", tokens.guest_days, *row[7] == "t", list_of(*row[8])};
}

/**
 * Set the settings of a module
 */
bool ansekai::games::set_module(Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                                const std::string &mode, const std::string &delivery, const std::string &encryption, const std::string &key_exchange, bool sdk_access,
                                std::optional<int> exclusive_in, const std::vector<std::string> &browser_modes)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    database.query("INSERT INTO game_modules (game_id, module, mode, delivery, encryption, key_exchange, sdk_access, exclusive_from, browser_modes) "
                   "VALUES ($1, $2, $3, $4, $5, $6, $7, CASE WHEN $8::int >= 0 THEN now() + $8::int * interval '1 second' END, "
                   "COALESCE($9::text[], '{webtransport,websocket}')) "
                   "ON CONFLICT (game_id, module) DO UPDATE SET mode = EXCLUDED.mode, delivery = EXCLUDED.delivery, "
                   "encryption = EXCLUDED.encryption, key_exchange = EXCLUDED.key_exchange, sdk_access = EXCLUDED.sdk_access, "
                   "exclusive_from = CASE WHEN $8::int IS NULL THEN game_modules.exclusive_from ELSE EXCLUDED.exclusive_from END, "
                   "browser_modes = COALESCE($9::text[], game_modules.browser_modes)",
                   {game_id, module, mode, delivery, encryption, key_exchange, sdk_access ? "true" : "false",
                    exclusive_in ? ansekai::db::Value(std::to_string(*exclusive_in)) : std::nullopt,
                    browser_modes.empty() ? std::nullopt : ansekai::db::Value(array_of(browser_modes))});

    return true;
}

/**
 * Set the rate limit rules and IP lists of a module
 */
bool ansekai::games::set_module_limits(Database &database, const std::string &owner_id, const std::string &game_id,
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
 * Is this an SDK that a game can turn on
 */
bool ansekai::games::known_sdk(std::string_view sdk)
{
    return std::ranges::contains(kSdks, sdk);
}

/**
 * Is this the plugin of an engine, which the owner can turn off
 */
bool ansekai::games::engine_sdk(std::string_view sdk)
{
    return std::ranges::contains(kEngineSdks, sdk);
}

/**
 * Set the SDKs of a game
 */
bool ansekai::games::set_sdks(Database &database, const std::string &owner_id, const std::string &game_id, const std::vector<std::string> &sdks)
{
    return !database.query("UPDATE games SET sdks = $1::text[] WHERE id = $2 AND owner_id = $3 AND deleted_at IS NULL RETURNING id", {array_of(sdks), game_id, owner_id}).empty();
}

/**
 * Set what only this module has
 */
bool ansekai::games::set_module_settings(Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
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
bool ansekai::games::set_token_settings(Database &database, const std::string &owner_id, const std::string &game_id, const std::string &type, int days)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    ansekai::players::set_token_settings(database, game_id, type, days);

    return true;
}

/**
 * Delete the guests not seen for this many days
 */
bool ansekai::games::set_guest_days(Database &database, const std::string &owner_id, const std::string &game_id, int days)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    ansekai::players::set_guest_days(database, game_id, days);

    return true;
}

/**
 * Count the guests a cleanup would delete now
 */
std::optional<int> ansekai::games::count_idle_guests(Database &database, const std::string &owner_id, const std::string &game_id, int days)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return std::nullopt;
    }

    return ansekai::players::count_idle_guests(database, game_id, days);
}

/**
 * Set the OAuth clients of Google whose tokens count
 */
bool ansekai::games::set_google_clients(Database &database, const std::string &owner_id, const std::string &game_id, const std::vector<std::string> &client_ids)
{
    if (!owns_game(database, owner_id, game_id))
    {
        return false;
    }

    std::string array = "{";

    for (const auto &id : client_ids)
    {
        array += (array.size() > 1 ? "," : "") + id;
    }

    array += "}";

    database.query("INSERT INTO game_auth_methods (game_id, method, enabled, client_ids) VALUES ($1, 'google', false, $2::text[]) "
                   "ON CONFLICT (game_id, method) DO UPDATE SET client_ids = EXCLUDED.client_ids",
                   {game_id, array});

    return true;
}

/**
 * Turn a sign in method on or off
 */
bool ansekai::games::set_auth_method(Database &database, const std::string &owner_id, const std::string &game_id,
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
