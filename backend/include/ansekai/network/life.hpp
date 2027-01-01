#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <chrono>
#include <stop_token>

namespace ansekai::network::life
{
    // A server that was brought back out of a copy, or moved, stands on two machines once the old one gets its power back: one name, one key, and each of them
    // takes the saves of players. So every server asks its own name who is there. Another machine with the same key and a later life is the server now, and
    // this one stops. Nobody else can say that: the answer is signed with the key of this server itself, or it has the paper of the owner for a main

    // Does root say that this machine isn't the server now: it is being brought back out of a copy, or it was moved away. It says why on the log
    bool set_aside(const core::Config &config);

    // Does the name of this server lead to a later life of it. It says so on the log
    bool over(db::Database &database);

    // What the name of this server answers when it is asked who is there: GET /api/network/life
    void add_routes(http::Router &router);

    // Ask again and again: a machine that was only cut off never starts again and has to hear it as well. It stops this server like systemd does
    void run(std::stop_token stop, std::chrono::seconds every);

    // How a server ends that isn't the one any more, systemd doesn't start it again after this
    inline constexpr int kOver = 78;
} // namespace ansekai::network::life
