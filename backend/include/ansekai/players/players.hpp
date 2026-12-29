#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/players/google.hpp"
#include "ansekai/players/tokens.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ansekai::players
{
    struct Player
    {
        std::string id;
        std::string game_id;
        std::string email; // Empty for a guest
        bool guest = false;
        bool verified = false;    // The player proved the address, a mail there reaches nobody else
        int64_t access_epoch = 0; // A session only opens while this is still the number of the account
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
        bool sdk_access = true;
        std::string module;
        std::string settings; // JSON, what only this module has
        bool exclusive = false; // Other connections are refused
        bool web_sdk = true;    // The game ships the Web SDK, which needs HTTP
        bool stopped = false;   // Deleted, or its account is held, every client is refused
        bool guest = false;     // Players can start without an account
        bool google = false;    // Players sign in with Google
        std::vector<std::string> google_clients; // The OAuth clients whose tokens count
        std::vector<std::string> browser_modes{"webtransport", "websocket"}; // What a browser takes while the module is on TCP or UDP
        std::vector<std::string> sdks;   // The SDKs the owner turned on
        std::string client_sdk;          // The one the caller names in X-Ansekai-SDK, empty when it names none like a browser
        std::string account;             // Whose game it is, empty for a room whose home on another server didn't say it
    };

    // How a game makes its tokens
    struct TokenSettings
    {
        std::string type;
        int days = 0;
        TokenKeys keys;
        int guest_days = 0; // Guests not seen for this long go, 0 keeps them
    };

    // A new session, the game client keeps the token
    struct NewSession
    {
        std::string token;
        std::optional<std::string> expires_at; // ISO 8601 in UTC, empty means that it never ends
    };

    // A row of the list in the panel, nothing about the password
    struct PlayerRow
    {
        std::string id;
        std::string email; // Empty for a guest
        bool google = false; // Signs in with Google
        std::string created_at;
        std::string last_sign_in_at; // Empty if the player never signed in
        int active_sessions = 0;
        bool verified = false; // Proved the email
    };

    struct PlayerPage
    {
        std::vector<PlayerRow> players;
        int total = 0; // All matches, not only this page
        int all_players = 0; // The numbers of the whole game, a search doesn't change them
        int signed_in = 0;
        int new_this_week = 0;
    };

    enum class SessionState
    {
        Active,
        Missing, // Never existed or the player signed out
        Expired
    };

    // Get the game of a key, empty means that the key is wrong
    std::optional<GameAccess> find_access(db::Database &database, std::string_view api_key, const std::string &module = "auth");

    // The game of a key that was checked here lately, empty for any other: it waits for nothing, a network thread sorts requests with it
    std::string game_of_key(std::string_view api_key);

    // Whose game it is, empty when this server has no such game
    std::string account_of(db::Database &database, const std::string &game_id);

    // Get the same for a game that a session already knows
    std::optional<GameAccess> find_access_by_id(db::Database &database, const std::string &game_id, const std::string &module = "auth");

    // Create a player of a game, empty means that the email is taken in this game
    std::optional<Player> create_player(db::Database &database, const std::string &game_id, const std::string &email,
                                        const std::string &password);

    // Create a guest of a game, it has no email and no password
    Player create_guest(db::Database &database, const std::string &game_id);

    enum class Upgrade
    {
        Done,
        EmailTaken,
        NotGuest // The player has an email already
    };

    // Give a guest an email and a password, its id and everything it kept stay
    Upgrade upgrade_guest(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &email,
                          const std::string &password, Player &player);

    // Sign in with a Google account, a new one becomes a player and a player with its email gets it
    // Empty means that the email belongs to a player with another Google account, created tells if the player is new
    std::optional<Player> google_player(db::Database &database, const std::string &game_id, const GoogleAccount &account, bool &created);

    // Give a guest a Google account, EmailTaken means that the account or its email is a player already
    Upgrade upgrade_guest_google(db::Database &database, const std::string &game_id, const std::string &player_id, const GoogleAccount &account,
                                 Player &player);

    // Did a mail of ours or Google prove the address of this player. A code over the mail account of a developer proves it to the developer alone, and only then
    // mails with words of the developer go there from an address of ours
    bool sure_of(db::Database &database, const std::string &player_id);

    // Check a password, empty means that the email or the password is wrong
    std::optional<Player> verify_player(db::Database &database, const std::string &game_id, const std::string &email,
                                        const std::string &password);

    // Get the token settings of a game, the first call makes its keys
    TokenSettings token_settings(db::Database &database, const std::string &game_id);

    // Set the type and the life of new tokens
    void set_token_settings(db::Database &database, const std::string &game_id, const std::string &type, int days);

    // Delete the guests not seen for this many days, 0 turns it off
    void set_guest_days(db::Database &database, const std::string &game_id, int days);

    // How many guests are not seen for this many days now, what a cleanup with these days would delete
    int count_idle_guests(db::Database &database, const std::string &game_id, int days);

    // Delete the guests of every game that turned it on, with their data. A few seconds at most: false when there are more, they go with the next call
    bool delete_idle_guests(db::Database &database);

    // Get a page of the players of a game from the newest, search looks inside the emails
    PlayerPage list_players(db::Database &database, const std::string &game_id, const std::string &search, int offset, int limit);

    // Delete a player and all sessions, false means that the game has no such player
    bool delete_player(db::Database &database, const std::string &game_id, const std::string &player_id);

    // Close all sessions of a player, false means that the game has no such player
    bool reset_sessions(db::Database &database, const std::string &game_id, const std::string &player_id);

    // The player with this address, nothing about a password is checked
    std::optional<Player> player_by_email(db::Database &database, const std::string &game_id, const std::string &email);

    // Does the player sign in with a password? One of Google may have none
    bool has_password(db::Database &database, const std::string &player_id);

    // Put a player on another address, for one that lost its mailbox or typed it wrong. Nobody proved it, and every session is closed
    Upgrade set_email(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &email);

    // Set a new password and close all sessions, false means that the game has no such player
    bool reset_password(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &password);

    // Open a session in the way that the game chose. Nothing when the old ways into the account closed since the player was read, like by a new password
    std::optional<NewSession> create_session(db::Database &database, const Player &player);

    // Close every way into an account that is open now: its sessions but the one that asks, the tickets of its codes, and a sign in that is on its way.
    // Call it inside of the transaction that changes what the account opens with
    void close_access(db::Database &database, const std::string &player_id, std::string_view keep_token = {});

    // Get the state of a token, a token only works for the game that it was made for
    SessionState session_player(db::Database &database, const std::string &game_id, std::string_view token, Player &player);

    // Close the session of a token
    void delete_session(db::Database &database, const std::string &game_id, std::string_view token);
} // namespace ansekai::players
