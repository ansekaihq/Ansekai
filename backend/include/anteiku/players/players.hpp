#pragma once

#include "anteiku/db/database.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace anteiku::players
{
    struct Player
    {
        std::string id;
        std::string game_id;
        std::string email;
    };

    // What a game key says about its game
    struct GameAccess
    {
        std::string game_id;
        bool email_password = false;
        std::string mode;
        std::string delivery;
        std::string encryption;
        std::string key_exchange;
        std::string limits; // JSON
    };

    // Get the game of a key, empty means that the key is wrong
    std::optional<GameAccess> find_access(db::Database &database, std::string_view api_key);

    // Get the same for a game that a session already knows
    std::optional<GameAccess> find_access_by_id(db::Database &database, const std::string &game_id);

    // Create a player of a game, empty means that the email is taken in this game
    std::optional<Player> create_player(db::Database &database, const std::string &game_id, const std::string &email,
                                        const std::string &password);

    // Check a password, empty means that the email or the password is wrong
    std::optional<Player> verify_player(db::Database &database, const std::string &game_id, const std::string &email,
                                        const std::string &password);

    // Open a session and get its token, the game client keeps it
    std::string create_session(db::Database &database, const std::string &player_id);

    // Get the player of a token, a token only works for the game that it was made for
    std::optional<Player> session_player(db::Database &database, const std::string &game_id, std::string_view token);

    // Close the session of a token
    void delete_session(db::Database &database, const std::string &game_id, std::string_view token);
} // namespace anteiku::players
