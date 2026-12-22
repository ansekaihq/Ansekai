#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace ansekai::logs
{
    // A line that a plugin or a loop printed, or the error that stopped it
    struct Line
    {
        std::string game_id;
        std::string name; // The plugin, the loop or the template of the room
        bool failed = false;
        std::string message;
    };

    // Keep lines of plugins, loops or rooms, source is plugin, loop or room; cheat keeps the reports of cheats of rooms, a line of JSON each
    // With ScyllaDB they live there for 30 days, without it this server keeps the last ones of every game, for 30 days too
    // Lines are a help, not data: while ScyllaDB is away they are dropped, false tells that
    bool write(db::Database &database, std::string_view source, const std::vector<Line> &lines);

    // The newest lines of a game, newest first, as the panel shows them: name, failed, message and at
    nlohmann::json recent(db::Database &database, std::string_view source, const std::string &game_id);

    // Lines of this server older than ScyllaDB keeps them go, a game that stopped printing keeps none for ever
    void sweep(db::Database &database);
} // namespace ansekai::logs
