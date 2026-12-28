#include "ansekai/games/games.hpp"

#include "ansekai/loops/loops.hpp"
#include "ansekai/players/stopped.hpp"

/**
 * Lock the games above the game limit and cut them here
 */
void ansekai::games::enforce_game_limit(db::Database &database, const std::string &owner_id)
{
    if (apply_game_limit(database, owner_id))
    {
        stop_locked_games(database, owner_id);
    }
}

/**
 * Stop what the locked games of an account run here
 */
void ansekai::games::stop_locked_games(db::Database &database, const std::string &owner_id)
{
    for (const auto &row : database.query("SELECT id FROM games WHERE owner_id = $1 AND locked_at IS NOT NULL AND deleted_at IS NULL", {owner_id}))
    {
        ansekai::loops::stop_game(*row[0]);
    }

    ansekai::players::follow_hold(database, owner_id);
}
