#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace ansekai::auth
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
        int max_room_tick_rate;        // Rooms tick at 1, 2, 4 and so on up to this
        int max_rooms;                 // Rooms of one game open at once
        int room_budget_ms;            // Time of shared threads that all rooms of a game take in one second
        int max_room_regions;          // Regions a game picks for its rooms
        int64_t included_cents;        // Use in a month the plan pays for, above it only what the developer allows in the overage limits
        std::optional<int> mail_accounts; // Own mail accounts one game connects, empty means no limit
        int mail_day;                  // Mails a day over addresses of ours, for all games together. 0 sends only tests
    };

    // A server of its own owner can give everyone the unlimited plan, Ansekai is open source
    inline constexpr std::string_view kUnlimited = "unlimited";

    // Get a plan by its id, empty means that there is no such plan
    // While everyone is unlimited every id gives the unlimited plan
    std::optional<Plan> find_plan(std::string_view id);

    // Can an account pick this plan by itself, the unlimited plan only comes from the admin of the server
    bool choosable_plan(std::string_view id);

    // Give everyone the unlimited plan on this server or stop it, the main reads it from its settings
    void set_everyone_unlimited(bool unlimited);

    bool everyone_unlimited();
} // namespace ansekai::auth
