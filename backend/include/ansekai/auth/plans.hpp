#pragma once

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ansekai::db
{
    class Database;
}

// The plans of this server as they stand in memory. They live in the table plans, plan_store changes them there
namespace ansekai::auth
{
    struct Plan
    {
        std::string id;                         // Small letters, digits and dashes. For good, no other plan ever gets it
        std::string name;                       // What people read
        std::string note_en = {};               // A few words below the price, empty for none
        std::string note_tr = {};
        int64_t cents = 0;                      // A month of the plan, usage above it comes on top. 0 only for solo
        bool featured = false;                  // The one the site puts forward
        std::optional<int64_t> stopped = {};    // Seconds since 1970 when it was sold last, empty while it is sold
        std::optional<int64_t> deleted = {};    // The same for a plan nobody has any more, bills and the history of accounts still find it
        std::optional<int> game_limit = {};     // Empty means no limit
        int64_t storage_bytes = 0;              // Cloud saves of all games of the account: Player Data, Realtime Database, files and the cache on disk
        int max_loops = 0;                      // Loops that run at once in one game
        int max_tick_rate = 0;                  // Ticks in a second
        int loop_budget_ms = 0;                 // Code time of all loops of a game in one second
        int64_t included_runs = 0;              // Plugin runs in a month that cost nothing, going over never stops a game
        int64_t max_file_size = 0;              // One file, a game can ask for less
        int64_t cache_memory = 0;               // Cache in memory that this server always keeps for the account, more is lent while there is room
        int64_t cache_disk = 0;                 // Cache on disk, it counts against the cloud saves
        int max_room_tick_rate = 0;             // Rooms tick at 1, 2, 4 and so on up to this
        int max_rooms = 0;                      // Rooms of one game open at once
        int room_budget_ms = 0;                 // Time of shared threads that all rooms of a game take in one second
        int max_room_regions = 0;               // Regions a game picks for its rooms
        int64_t included_cents = 0;             // Use in a month the plan pays for, above it only what the developer allows in the overage limits
        std::optional<int> mail_accounts = {};  // Own mail accounts one game connects, empty means no limit
        int mail_day = 0;                       // Mails a day over addresses of ours, for all games together. 0 sends only tests
    };

    // The plan every account starts with, it costs nothing and can't be stopped or deleted
    inline constexpr std::string_view kSolo = "solo";

    // A server of its own owner can give everyone the unlimited plan, Ansekai is open source. It is part of the build and no row of the table
    inline constexpr std::string_view kUnlimited = "unlimited";

    // The limits of an account with this plan, a deleted plan has them too. Empty means that there is no such plan
    // While everyone is unlimited every id gives the unlimited plan
    std::optional<Plan> find_plan(std::string_view id);

    // The same for the places that need limits whatever the database says: an id that is no plan has those of solo, and the log says so once
    Plan plan_or_free(std::string_view id);

    // The plan as it stands in the table, also while everyone is unlimited: for its price, its name and what the admin does with it
    std::optional<Plan> plan_row(std::string_view id);

    // Every plan of the table, the deleted ones too, by price and then by id
    std::vector<Plan> all_plans();

    // The same without the deleted ones, and only those that are sold: solo is always one of them
    std::vector<Plan> living_plans();
    std::vector<Plan> sold_plans();

    // The name of a plan as people read it, an id nobody knows stays as it is
    std::string plan_label(std::string_view id);

    // Where a plan stands among the others: by its price, and by its id when two cost the same. An id that is no plan of the table is below every plan
    std::pair<int64_t, std::string> plan_rank(std::string_view id);

    // Solo, studio and live: every server has them from its first start with the same limits, also one of an older build
    bool part_of_the_build(std::string_view id);

    // Can the admin give an account this plan: every one that isn't deleted, sold or not. The unlimited plan isn't one, it only comes from the settings of the server
    bool choosable_plan(std::string_view id);

    // Can an account take this plan by itself: solo and those that are sold
    bool sellable_plan(std::string_view id);

    // Is this a plan that costs something, whether it is sold, stopped or deleted
    bool paid_plan(std::string_view id);

    // A plan as every page and every server reads it. The budgets are for the admin and for other servers, pages for developers leave them out
    nlohmann::json plan_json(const Plan &plan);
    nlohmann::json budgets_json(const Plan &plan);

    // Plans in the order they came, each like plan_json
    nlohmann::json plans_json(const std::vector<Plan> &plans);

    // Read limits and budgets as plan_json and budgets_json write them into a plan. This is the one place that knows what a plan may give: what the admin types and
    // what a server hears from the main both pass here. Gives the name of the first field that is missing or out of its range, empty when all are fine
    std::string check_limits(const nlohmann::json &limits, const nlohmann::json &budgets, Plan &plan);

    // The plans as they stand in the database. Held, nobody changes one or gives one to somebody until the transaction of the caller ends
    std::vector<Plan> read_plans(db::Database &database, bool hold = false);

    // Read the plans of the database into memory, at the start and after each change. The three plans of the build stand there until then
    void load_plans(db::Database &database);

    // Put plans into memory in place of the ones there. load_plans() does it with those of the database, a test without one with its own
    void set_plans(std::vector<Plan> plans);

    // Give everyone the unlimited plan on this server or stop it, the main reads it from its settings
    void set_everyone_unlimited(bool unlimited);

    bool everyone_unlimited();
} // namespace ansekai::auth
