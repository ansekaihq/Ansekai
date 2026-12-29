#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/players/players.hpp"

#include <optional>
#include <string>
#include <string_view>

// Codes that show who has a mailbox: for a player who forgot the password, to prove the address, and to move to another one. They go out through the mail
// account of the game. The game client gets a ticket at once and the player types the code of the mail, only both together do something.
// Whoever asks learns nothing about others: an address without a player gets a ticket that looks and lives the same
namespace ansekai::players::codes
{
    inline constexpr const char *kReset = "reset";
    inline constexpr const char *kVerify = "verify";
    inline constexpr const char *kChange = "change";

    // The letters of a code, made from the hash of its ticket, what it is for and the address it goes to. Empty without a key file
    std::string code_of(std::string_view purpose, std::string_view ticket_hash, std::string_view address);

    struct Wish
    {
        std::string purpose;
        std::string game_id;
        std::optional<Player> player; // Nobody has the address
        std::string address;          // Where the code goes
        std::string locale;
    };

    // Does a player who proved the address prove it once more: the game writes from an address of ours now, and that proof came over the server of its developer
    bool again(db::Database &database, const Player &player);

    // A ticket for a code, with a mail when there is room for one. Without room it opens with the code of a mail that is in the inbox already, so nobody
    // closes the way of a player by asking again and again. Empty when the game has no mail account that can send
    std::string ask(db::Database &database, const Wish &wish);

    enum class Answer
    {
        Done,
        Wrong,   // Another try is left, or none: the next one says expired then
        Expired, // No such ticket, too old, used, out of tries, or the account changed since
        Taken    // Another player has the new address meanwhile
    };

    struct Done
    {
        Answer answer = Answer::Expired;
        std::string player_id;
        bool verified = false; // The first time this player proved an address
    };

    // Set a new password with a code. The password is only hashed when the code is the right one, it takes its time and no lock is held for it
    Done reset(db::Database &database, const std::string &game_id, const std::string &ticket, const std::string &code, const std::string &password);

    struct Confirmed
    {
        Answer answer = Answer::Expired;
        Player player;          // As it is now
        bool verified = false;  // The first time this player proved an address
    };

    // Prove the address or move to the new one, for the player that is signed in with this token. A move from a proven address wants the code of both
    Confirmed confirm(db::Database &database, const Player &player, std::string_view token, const std::string &ticket, const std::string &code, const std::string &current_code);
} // namespace ansekai::players::codes
