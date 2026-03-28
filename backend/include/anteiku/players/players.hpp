#pragma once

#include "anteiku/db/database.hpp"
#include "anteiku/players/tokens.hpp"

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

    // How a game makes its tokens
    struct TokenSettings
    {
        std::string type;
        int days = 0;
        TokenKeys keys;
    };

    // A new session, the game client keeps the token
    struct NewSession
    {
        std::string token;
        std::string expires_at; // ISO 8601 in UTC
    };

    enum class SessionState
    {
        Active,
        Missing, // Never existed or the player signed out
        Expired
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

    // Get the token settings of a game, the first call makes its keys
    TokenSettings token_settings(db::Database &database, const std::string &game_id);

    // Set the type and the life of new tokens
    void set_token_settings(db::Database &database, const std::string &game_id, const std::string &type, int days);

    // Open a session in the way that the game chose
    NewSession create_session(db::Database &database, const Player &player);

    // Get the state of a token, a token only works for the game that it was made for
    SessionState session_player(db::Database &database, const std::string &game_id, std::string_view token, Player &player);

    // Close the session of a token
    void delete_session(db::Database &database, const std::string &game_id, std::string_view token);
} // namespace anteiku::players
