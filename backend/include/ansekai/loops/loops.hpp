#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <string>

namespace ansekai::loops
{
    // Add the routes of /api/game/loops, only the panel talks to loops, clients reach them through data and realtime
    void add_routes(http::Router &router);

    // Start the loops that were running when the server stopped, their memory is new but the owner wanted them on
    void resume(db::Database &database);

    // Stop what a plan doesn't allow anymore, it runs after a plan change
    void apply_plan(const std::string &owner_id);

    // Stop every running loop of a game that was deleted or whose account is held, the developer starts them again later
    void stop_game(const std::string &game_id, const std::string &reason = "the game is stopped");

    // The same for every game of an account
    void stop_games_of(const std::string &owner_id);

    // What the loops of a game do now, from the last whole second
    struct Live
    {
        int running = 0;
        int64_t memory = 0; // Bytes the running loops hold
        int64_t ticks = 0;  // Ticks of every loop in the last second
        int64_t micros = 0; // Time inside the code in the last second, a million is one core
    };

    // Get what the loops of a game do now
    Live live(const std::string &game_id);

    // Count the memory that running loops held since the last time
    void meter_memory();

    // Write the waiting log lines, a loop can't cost a database write for every line
    void flush_logs(db::Database &database);
} // namespace ansekai::loops
