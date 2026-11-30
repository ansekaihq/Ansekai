#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

#include <stop_token>
#include <string>

// What goes wrong on the servers reaches the admins: by email, in a Telegram chat and in a Discord channel, as the admin side sets them.
// A problem is told when it starts, again every half hour while it holds and once when it is over; a node tells the main, the main tells the admins
namespace ansekai::site::alerts
{
    void configure(const core::Config &config);

    // A problem that holds now, the key names it on this server; the same key again only changes its words
    void raise(const std::string &key, const std::string &title, const std::string &detail);

    // The problem of the key is over
    void clear(const std::string &key);

    // Something that happened once, like a chargeback or a crash
    void tell(const std::string &title, const std::string &detail);

    // A start after a stop without a shutdown is told, a shutdown says it was one
    void started();
    void stopping();

    // Look at the server every half minute and send what waits, on the current thread until the stop
    void run(std::stop_token stop);

    // /api/health for the services that watch from outside, the settings of the admin side and the calls of the nodes
    void add_routes(http::Router &router);
} // namespace ansekai::site::alerts
