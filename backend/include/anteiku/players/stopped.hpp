#pragma once

#include "anteiku/db/database.hpp"

#include <chrono>
#include <optional>
#include <string>

namespace anteiku::link
{
    class SessionTable;
}

// A game that was deleted or whose account is held loses its clients that are already connected, not only the next ones
// Every message on a connection of it is refused, its sessions go and its WebSockets close within seconds
namespace anteiku::players
{
    // The sessions of TCP and UDP, the ones of a stopped game are removed
    void watch_sessions(link::SessionTable &sessions);

    // Cut the clients of a game until the time, empty means for good
    void stop_clients(const std::string &game_id, std::optional<std::chrono::system_clock::time_point> until = std::nullopt);

    // Let them back, like when a hold is lifted
    void resume_clients(const std::string &game_id);

    // Are the clients of a game cut now, a hold whose time passed isn't
    bool clients_stopped(const std::string &game_id);

    // Cut or let back the clients of every game of an account after its hold changed
    void follow_hold(db::Database &database, const std::string &owner_id);
} // namespace anteiku::players
