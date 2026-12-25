#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Code of games runs inside the server, so a fault that some code brings out ends the server for everyone. A loop comes back with the start and would
// bring it out again. So a process that dies writes down for whose game its thread worked. The code of a game the server died with twice in a day
// rests here for a day, and longer every time it happens again: whatever the game changes, and no other game with the same code pays for it
namespace ansekai::core::crashes
{
    // What the owner of the code hears while it rests
    inline constexpr const char *kRests = "this server ended more than once while code of this game ran. Its code rests here for a day or longer, the admins know";

    struct Death
    {
        std::string game;
        std::string account; // Empty for a room of a home that didn't say whose game it is
        int64_t at = 0;      // Seconds since 1970
        bool fresh = false;  // Since the last start, nobody heard of it yet
    };

    // A game, or an account with all of its games
    struct Rest
    {
        std::string game; // One of the two is empty
        std::string account;
        int64_t until = 0; // Seconds since 1970
    };

    // Read what the processes before this one wrote and get ready to write, the build says which server it was. Gives every death of the last week, the
    // games and the accounts they blame rest from here on. One account that makes a new game for every death rests with all of its games
    std::vector<Death> watch(const std::string &path, const std::string &build);

    // The code of this game, or of every game of its account, rests on this server
    bool resting(const std::string &game, const std::string &account);

    // Everything that rests here now
    std::vector<Rest> rests();

    // An admin found that the game or the account isn't to blame: its deaths are forgotten and its code runs again. False when it doesn't rest
    bool lift(const std::string &game, const std::string &account);

    // This thread works for this game while it lives
    class Running
    {
    public:
        Running(const std::string &game, const std::string &account);

        // Destructor
        ~Running();

        Running(const Running &) = delete;
        Running &operator=(const Running &) = delete;

    private:
        bool outer_;
    };
} // namespace ansekai::core::crashes
