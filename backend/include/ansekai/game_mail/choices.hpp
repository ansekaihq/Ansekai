#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <string>

// Two things a player can say at the end of every mail a game writes: no more of this kind, and no more from this address. The home of the game makes the
// link and serves its page. Opening it changes nothing, mail servers open every link to look for viruses: only a button does
namespace ansekai::game_mail
{
    // What one mail of a game is about
    struct Choice
    {
        std::string game;
        std::string player;
        std::string email; // The mailbox it goes to
        std::string template_id;
        std::string template_name;
        std::string address; // The sender
    };

    // The page for the choices of a mail. The key behind it is a random one of the database, the link has it locked. Throws when this server has no key file
    std::string choice_link(db::Database &database, const Choice &choice);

    // The same page for a mail an owner sent to have a look, it only says what it is
    std::string sample_link();

    // The address of the site, the links of a main lead there. A node has only its own name
    void set_site(const std::string &public_url);

    // Did the player say no to such a mail
    bool refused(db::Database &database, const std::string &player_id, const std::string &template_id, const std::string &template_name, const std::string &address);

    // Add the page and what its buttons do
    void add_choice_routes(http::Router &router);
} // namespace ansekai::game_mail
