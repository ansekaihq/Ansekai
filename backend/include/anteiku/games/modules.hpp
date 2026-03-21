#pragma once

#include "anteiku/db/database.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace anteiku::games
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
    };

    // Everything that the panel shows about a game
    struct GameDetail
    {
        std::string id;
        std::string name;
        std::string genre;
        std::string created_at;
        std::string api_key;
        ModuleConfig auth;
        ModuleConfig data;
        ModuleConfig realtime;
        ModuleConfig plugins;
        std::string token_type;
        int token_days = 0;
        std::string token_public_key; // Hex
        bool email_password = false;
    };

    // Check a module against the list of modules
    bool known_module(std::string_view module);

    // Check a connection mode
    bool known_mode(std::string_view mode);

    // Check a delivery guarantee that a module can ask for
    bool allowed_delivery(std::string_view module, std::string_view delivery);

    // Check an encryption method, a module of accounts always needs one
    bool known_encryption(std::string_view encryption);

    // Check a key exchange
    bool known_key_exchange(std::string_view key_exchange);

    // Check a sign in method of the auth module
    bool known_auth_method(std::string_view method);

    // Get a game of an account, empty means that it has no such game
    std::optional<GameDetail> find_game(db::Database &database, const std::string &owner_id, const std::string &game_id);

    // Set the settings of a module, false means that the account has no such game
    bool set_module(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                    const std::string &mode, const std::string &delivery, const std::string &encryption, const std::string &key_exchange, bool sdk_access);

    // Set the rate limit rules and IP lists of a module, false means that the account has no such game
    bool set_module_limits(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                           const std::string &limits);

    // Set how the tokens of a game work, false means that the account has no such game
    bool set_token_settings(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &type, int days);

    // Set what only this module has, false means that the account has no such game
    bool set_module_settings(db::Database &database, const std::string &owner_id, const std::string &game_id, const std::string &module,
                             const std::string &settings);

    // Turn a sign in method on or off, false means that the account has no such game
    bool set_auth_method(db::Database &database, const std::string &owner_id, const std::string &game_id,
                         const std::string &method, bool enabled);
} // namespace anteiku::games
