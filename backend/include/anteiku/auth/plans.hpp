#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace anteiku::auth
{
    struct Plan
    {
        std::string_view id;
        std::optional<int> game_limit; // Empty means no limit
        int64_t storage_bytes;         // Cloud saves of all games of the account: Player Data, Realtime Database, files and the cache on disk
        int max_loops;                 // Loops that run at once in one game
        int max_tick_rate;             // Ticks in a second
        int loop_budget_ms;            // Code time of all loops of a game in one second
        int64_t included_runs;         // Plugin runs in a month that cost nothing, going over never stops a game
        int64_t max_file_size;         // One file, a game can ask for less
        int64_t cache_memory;          // Cache in memory that this server always keeps for the account, more is lent while there is room
        int64_t cache_disk;            // Cache on disk, it counts against the cloud saves
        int dollars;                   // A month of the plan, usage above it comes on top
    };

    // Get a plan by its id, empty means that there is no such plan
    std::optional<Plan> find_plan(std::string_view id);
} // namespace anteiku::auth
