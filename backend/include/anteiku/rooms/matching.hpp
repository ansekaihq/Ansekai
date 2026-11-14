#pragma once

#include "anteiku/db/database.hpp"

#include <expected>
#include <string>

// Players wait in line for a template in a region, a room opens for them when enough of them wait or the wait of the template is over
// The line lives in the memory of the home of the game, a player that is still looking asks again after a restart
namespace anteiku::rooms::matching
{
    // Put a player in line, an empty region takes the first region of the game, the region it waits in comes back or an error code
    std::expected<std::string, std::string> enter(db::Database &database, const std::string &game_id, const std::string &player_id, const std::string &template_name,
                                                  const std::string &region);

    // Take a player out of line, false when it wasn't waiting
    bool leave(const std::string &game_id, const std::string &player_id);

    // Is the player in line now
    bool waiting(const std::string &game_id, const std::string &player_id);

    // Open the rooms that the lines are ready for, the rooms thread calls it a few times a second
    void run(db::Database &database);
} // namespace anteiku::rooms::matching
