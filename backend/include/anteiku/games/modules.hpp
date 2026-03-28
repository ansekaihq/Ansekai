#pragma once

#include "anteiku/db/database.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace anteiku::games
{
    // Everything that the panel shows about a game
    struct GameDetail
    {
        std::string id;
        std::string name;
        std::string genre;
        std::string created_at;
        std::string api_key;
        std::string auth_delivery;
        bool email_password = false;
    };

    // Check a module against the list of modules
    bool known_module(std::string_view module);

    // Check a delivery guarantee that a module can ask for
    bool allowed_delivery(std::string_view module, std::string_view delivery);

    // Check a sign in method of the auth module
    bool known_auth_method(std::string_view method);

    // Get a game of an account, empty means that it has no such game
    std::optional<GameDetail> find_game(db::Database &database, const std::string &owner_id, const std::string &game_id);

    // Set the delivery guarantee of a module, false means that the account has no such game
    bool set_module_delivery(db::Database &database, const std::string &owner_id, const std::string &game_id,
                             const std::string &module, const std::string &delivery);

    // Turn a sign in method on or off, false means that the account has no such game
    bool set_auth_method(db::Database &database, const std::string &owner_id, const std::string &game_id,
                         const std::string &method, bool enabled);
} // namespace anteiku::games
