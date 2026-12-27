#pragma once

#include "ansekai/http/router.hpp"

#include <string>

namespace ansekai::game_mail
{
    // Add the routes of the mail page of a game
    void add_routes(http::Router &router);

    // Tell the owner with a mail of this site that the mail accounts of a game changed. Whoever holds a session of the owner for a moment could put the codes
    // of all players on an own mail server, and nothing else would show it. The main tells it, also for a game on another server: the status is the answer of
    // that one, and no answer counts like a yes
    void tell_owner(const http::Request &request, const std::string &user_id, const std::string &game_id, int status);
} // namespace ansekai::game_mail
