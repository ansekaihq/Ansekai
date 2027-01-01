#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Which machine is the main, and what one may do that isn't sure of it. Without the database, the network and a clock, so each rule has a test of its own
namespace ansekai::office::rules
{
    // What the root key signs when a main comes back out of a copy: from this number on the machine with this key is the main
    struct Paper
    {
        std::string network;
        std::string name;                // Of the main, as the members call it
        std::string key;                 // Its orders are signed with it, Ed25519 as hex
        int64_t number = 0;
        int64_t made_at = 0;             // Seconds since 1970
        std::optional<int64_t> copy_at;  // When the copy was made the main came out of
    };

    // Read the text of a paper. Nothing when it isn't one: the signature says who wrote it and not that it makes sense
    std::optional<Paper> read_paper(std::string_view text);

    // Does the first one take the place of the second. A number that was given twice goes to the paper that was made later, both are from the owner
    bool newer(const Paper &one, const Paper &other);

    // The starts of a main as a member heard them. Every start says which ones came before it, so one that a later one took the place of can't speak again:
    // when it does, two machines run on copies of one disk
    struct Runs
    {
        std::string now;
        int64_t heard_at = 0;    // Seconds, when that one spoke last
        std::set<std::string> over;
        int64_t twice_at = 0;    // When two of them were heard last
    };

    // A main asked: is there another one beside it. Silent is how long the last one may be quiet before any other start is believed, longer than the time
    // between two questions
    bool heard_twice(Runs &runs, const std::string &run, const std::vector<std::string> &before, int64_t now, int64_t silent);

    // What one member said when it was asked whether this server is the main
    struct Said
    {
        bool answered = false;
        bool older = false;   // Its release knows nothing of this, and of no other main either
        bool proven = false;  // It checked who asks
        bool twice = false;   // It hears two machines with this number
        int64_t number = 0;   // The highest it knows
    };

    // Is it a yes. A higher number without a good paper is no yes and nothing more: only a paper makes a main step down
    bool says_yes(const Said &said, int64_t number);

    // Mails and orders need one yes, a card needs more than half of the members: a main that is cut off with some of them must not charge beside another one.
    // A main with no other member has nobody to ask
    bool may_send(int members, int yes);
    bool may_charge(int members, int yes);

    // What a node holds, as it says it itself
    struct Game
    {
        std::string id;
        std::string key;
        std::string owner;
        bool deleted = false;
        int64_t made_at = 0; // Seconds since 1970, 0 when it doesn't say
    };

    // What to do with the games the members hold, once all of them answered
    struct Games
    {
        std::map<std::string, std::string> back;    // Unknown here and held by one: the game and its server
        std::set<std::string> twice;                // An id or a key that two of them claim, or that is somebody else's here
        std::map<std::string, std::string> deleted; // Deleted on its home since the copy
        std::map<std::string, std::string> missing; // Here it is ready, its home doesn't know it
        std::map<std::string, std::string> before;  // Older than the copy and not in it: it was taken away here, like with an account its owner closed
    };

    // A game as the main knows it, with its home
    struct Known
    {
        std::string key;
        std::string home;
        bool deleted = false;
    };

    // The main is right about every game it knows, a member only speaks for games it is the home of. Whoever claims what isn't its own gets nothing, and only what
    // was made after `since` can have been lost with the copy
    Games compare_games(const std::map<std::string, Known> &here, const std::map<std::string, std::vector<Game>> &there, int64_t since = 0);
} // namespace ansekai::office::rules
