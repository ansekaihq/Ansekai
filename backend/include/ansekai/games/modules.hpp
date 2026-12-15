#pragma once

#include "ansekai/db/database.hpp"

#include <optional>
#include <string>
#include <vector>
#include <string_view>

namespace ansekai::games
{
    // The settings of one module of a game
    struct ModuleConfig
    {
        std::string mode;
        std::string delivery;
        std::string encryption;
        std::string key_exchange;
        std::string limits;   // JSON
        std::string settings; // JSON, what only this module has
        bool sdk_access = true;
        bool exclusive = false;      // Only this connection answers now
        std::string exclusive_from;  // When that starts, empty if it is off
        std::vector<std::string> browser_modes{"webtransport", "websocket"}; // What a browser takes for TCP or UDP, in the order it tries them
    };

    // Everything that the panel shows about a game
    struct GameDetail
    {
        std::string id;
        std::string name;
        std::string created_at;
        std::string api_key;
        ModuleConfig auth;
        ModuleConfig data;
        ModuleConfig realtime;
        ModuleConfig plugins;
        ModuleConfig storage;
        ModuleConfig cache;
        ModuleConfig content;
        std::string token_type;
        int token_days = 0;
        std::string token_public_key; // Hex
        bool email_password = false;
        std::vector<std::string> sdks;
        bool guest = false; // Players can start without an account
        int guest_days = 0; // Guests not seen for this long go, 0 keeps them
        bool google = false;
        std::vector<std::string> google_clients; // The OAuth clients of Google whose tokens count
    };

    // Check a module against the list of modules
    bool known_module(std::string_view module);

    // A module that only answers over HTTP, a client opens no socket or link for it
    bool http_only(std::string_view module);

    // Is this the key of the own settings of a plugin, like plugin:<id>
    bool plugin_key(std::string_view module);

    // Does the game have this module, a plugin key only counts while that plugin keeps its own settings
    bool module_in_game(db::Database &database, const std::string &game_id, const std::string &module);

    // Get the settings of a module, a module that was never touched gets the defaults
    ModuleConfig find_module(db::Database &database, const std::string &game_id, const std::string &module);

    // Check a connection mode
    bool known_mode(std::string_view mode);

    // Files stream, so storage takes no TCP or UDP: their packets carry calls, and its bytes would need another road anyway
    // Content only takes HTTP, its answer is cached with an etag
    bool allowed_mode(std::string_view module, std::string_view mode);

    // Check a delivery guarantee that a module can ask for
    bool allowed_delivery(std::string_view module, std::string_view delivery);

    // Check an encryption method, a module of accounts always needs one
    bool known_encryption(std::string_view encryption);

    // Check a key exchange
    bool known_key_exchange(std::string_view key_exchange);

    // Read what browsers take for TCP or UDP: one or both of webtransport and websocket, put in the order a browser tries them, empty when it is wrong
    std::vector<std::string> browser_modes_of(const std::vector<std::string> &modes);

    // Check a sign in method of the auth module
    bool known_auth_method(std::string_view method);

    // Get a game of an account, empty means that it has no such game
    std::optional<GameDetail> find_game(db::Database &database, const std::string &owner_id, const std::string &game_id);

    // Set the settings of a module, exclusive_in turns Only this connection on after that many seconds, a negative one turns it off, empty keeps it, false means that the account has no such game
    // Empty browser modes keep the ones the module has
    bool set_module(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                    const std::string &mode, const std::string &delivery, const std::string &encryption, const std::string &key_exchange, bool sdk_access,
                    std::optional<int> exclusive_in, const std::vector<std::string> &browser_modes = {});

    // Set the rate limit rules and IP lists of a module, false means that the account has no such game
    bool set_module_limits(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                           const std::string &limits);

    // Set how the tokens of a game work, false means that the account has no such game
    bool set_token_settings(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &type, int days);

    // Delete the guests not seen for this many days, 0 turns it off, false means that the account has no such game
    bool set_guest_days(db::Database &database, const std::string &owner_id, const std::string &game_id, int days);

    // How many guests a cleanup with these days would delete now, empty means that the account has no such game
    std::optional<int> count_idle_guests(db::Database &database, const std::string &owner_id, const std::string &game_id, int days);

    // Is this an SDK that a game can turn on
    bool known_sdk(std::string_view sdk);

    // Is this the plugin of an engine, a game refuses it while it is off
    bool engine_sdk(std::string_view sdk);

    // Set the SDKs of a game, false means that the account has no such game
    bool set_sdks(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::vector<std::string> &sdks);

    // Set what only this module has, false means that the account has no such game
    bool set_module_settings(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                             const std::string &settings);

    // Set the OAuth clients of Google whose tokens count, false means that the account has no such game
    // The caller checks the ids, they go into an array as they are
    bool set_google_clients(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::vector<std::string> &client_ids);

    // Turn a sign in method on or off, false means that the account has no such game
    bool set_auth_method(db::Database &database, const std::string &owner_id, const std::string &game_id,
                         const std::string &method, bool enabled);
} // namespace ansekai::games
