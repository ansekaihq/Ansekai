#pragma once

#include "ansekai/db/database.hpp"

#include <map>
#include <string>

namespace ansekai::game_mail
{
    // A mail the code of a game wants to go out
    struct Order
    {
        std::string player;
        std::string from; // One of the connected addresses, empty is the main one
        std::string template_name;
        std::string language; // One of its languages, empty is the first one of the template
        std::map<std::string, std::string> params;
        std::string key; // The same key for the same player sends nothing twice
    };

    // What became of it, for the code and for the logs of the game. Neither says the address of the player, code never learns it
    struct Placed
    {
        bool done = false;
        std::string word;   // already_sent when done, else why not
        std::string detail; // The name of a parameter, a template, a language or the sender that was asked for
        bool quiet = false; // The developer wants no line about it in the logs
        std::string reason = {}; // For the logs, when the word alone doesn't say what to do
    };

    // Put a mail in line, inside of the transaction of the code: a run that fails or that only is a test sends nothing. It reads the row of the player and
    // never holds it, so mails of two runs don't wait for each other
    Placed place(db::Database &database, const std::string &game_id, const Order &order);

    // The line for the logs of the game
    std::string log_line(const Placed &placed);
} // namespace ansekai::game_mail
