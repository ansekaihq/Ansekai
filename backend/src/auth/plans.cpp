#include "ansekai/auth/plans.hpp"

#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>

/**
 * Usings
 */
using ansekai::auth::Plan;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int64_t kMegabyte = 1000 * 1000;
constexpr int64_t kGigabyte = 1000 * kMegabyte;
constexpr int64_t kMillion = 1000 * 1000;
constexpr std::array<std::string_view, 3> kOfTheBuild = {ansekai::auth::kSolo, "studio", "live"};
constexpr std::size_t kMostSaid = 100; // Unknown ids the log names, each once

// What a plan can give at most. The code that runs games counts on these: a game never has more than 50 loops, the rooms of one get at most 4 seconds of
// threads in a second, and a server keeps 256 MB of cache in memory for everybody
constexpr int64_t kMostGames = 1000;
constexpr int64_t kMostStorage = 1000 * 1000 * kGigabyte;
constexpr int64_t kMostLoops = 50;
constexpr int64_t kMostTickRate = 60;
constexpr int64_t kLeastLoopBudget = 10;
constexpr int64_t kMostLoopBudget = 1000;
constexpr int64_t kMostRuns = 1000 * 1000 * kMillion;
constexpr int64_t kMostFile = 50 * kGigabyte;
constexpr int64_t kMostCacheMemory = 256 * kMegabyte;
constexpr int64_t kMostRooms = 10000;
constexpr int64_t kMostRoomTickRate = 128;
constexpr int64_t kLeastRoomBudget = 100;
constexpr int64_t kMostRoomBudget = 4000;
constexpr int64_t kMostRegions = 100;
constexpr int64_t kMostIncluded = 1000000;
constexpr int64_t kMostMailAccounts = 100;
constexpr int64_t kMostMails = 10000;

namespace
{
    // The plans until the database was read, the migration that made the table has the same three. The limits of a plan never change once it is out, so neither do these
    std::vector<Plan> plans_of_the_build()
    {
        return {{.id = std::string(ansekai::auth::kSolo), .name = "Solo", .note_en = "For your first game", .note_tr = "İlk oyunun için", .cents = 0, .game_limit = 1, .storage_bytes = kGigabyte,
                 .max_loops = 1, .max_tick_rate = 5, .loop_budget_ms = 50, .included_runs = kMillion, .max_file_size = 50 * kMegabyte, .cache_memory = kMegabyte, .cache_disk = 50 * kMegabyte,
                 .max_room_tick_rate = 8, .max_rooms = 5, .room_budget_ms = 500, .max_room_regions = 1, .included_cents = 200, .mail_accounts = 1, .mail_day = 0},
                {.id = "studio", .name = "Studio", .note_en = "", .note_tr = "", .cents = 4900, .featured = true, .game_limit = 5, .storage_bytes = 50 * kGigabyte,
                 .max_loops = 5, .max_tick_rate = 20, .loop_budget_ms = 200, .included_runs = 10 * kMillion, .max_file_size = kGigabyte, .cache_memory = 32 * kMegabyte, .cache_disk = 500 * kMegabyte,
                 .max_room_tick_rate = 32, .max_rooms = 100, .room_budget_ms = 2000, .max_room_regions = 3, .included_cents = 2000, .mail_accounts = 5, .mail_day = 1000},
                {.id = "live", .name = "Live", .note_en = "", .note_tr = "", .cents = 29900, .game_limit = std::nullopt, .storage_bytes = 500 * kGigabyte,
                 .max_loops = 20, .max_tick_rate = 60, .loop_budget_ms = 1000, .included_runs = 100 * kMillion, .max_file_size = 5 * kGigabyte, .cache_memory = 256 * kMegabyte, .cache_disk = 5 * kGigabyte,
                 .max_room_tick_rate = 128, .max_rooms = 1000, .room_budget_ms = 4000, .max_room_regions = 10, .included_cents = 7500, .mail_accounts = std::nullopt, .mail_day = 10000}};
    }

    // No limit that matters on a server of one owner, the numbers only keep the arithmetic away from overflows
    Plan unlimited_plan()
    {
        return {.id = std::string(ansekai::auth::kUnlimited), .name = "Unlimited", .note_en = "", .note_tr = "", .cents = 0, .game_limit = std::nullopt, .storage_bytes = kMostStorage,
                .max_loops = 100, .max_tick_rate = 60, .loop_budget_ms = 1000, .included_runs = kMostRuns, .max_file_size = kMostFile, .cache_memory = kMostCacheMemory, .cache_disk = 1000 * kGigabyte,
                .max_room_tick_rate = 128, .max_rooms = 10000, .room_budget_ms = 4000, .max_room_regions = 100, .included_cents = 0, .mail_accounts = std::nullopt, .mail_day = 10000};
    }

    std::mutex mutex;
    std::shared_ptr<const std::vector<Plan>> current = std::make_shared<const std::vector<Plan>>(plans_of_the_build());
    std::atomic<bool> unlimited_for_everyone = false;

    // The table as it was read last. Whoever has it keeps it, a change puts another one in its place
    std::shared_ptr<const std::vector<Plan>> table()
    {
        std::scoped_lock lock(mutex);

        return current;
    }

    // A whole number of a field in its range
    template <typename Number> bool read_number(const json &from, const char *name, int64_t least, int64_t most, Number &into)
    {
        auto field = from.is_object() ? from.find(name) : from.end();

        if (field == from.end() || !field->is_number_integer() || field->template get<int64_t>() < least || field->template get<int64_t>() > most)
        {
            return false;
        }

        into = static_cast<Number>(field->template get<int64_t>());

        return true;
    }

    // The same for a field that is null when there is no limit
    bool read_limit(const json &from, const char *name, int64_t least, int64_t most, std::optional<int> &into)
    {
        auto field = from.is_object() ? from.find(name) : from.end();
        int number = 0;

        if (field != from.end() && field->is_null())
        {
            into = std::nullopt;
            return true;
        }

        if (!read_number(from, name, least, most, number))
        {
            return false;
        }

        into = number;

        return true;
    }
} // namespace

/**
 * Get the limits of a plan by its id
 */
std::optional<Plan> ansekai::auth::find_plan(std::string_view id)
{
    // A node hears unlimited as the plan of the account, the main has it for everyone
    if (unlimited_for_everyone || id == kUnlimited)
    {
        return unlimited_plan();
    }

    return plan_row(id);
}

/**
 * Get the limits of a plan, those of solo when nobody knows it
 */
Plan ansekai::auth::plan_or_free(std::string_view id)
{
    if (auto plan = find_plan(id))
    {
        return *plan;
    }

    {
        static std::mutex said_mutex;
        static std::set<std::string, std::less<>> said;
        std::scoped_lock lock(said_mutex);

        if (said.size() < kMostSaid && said.emplace(id).second)
        {
            std::cerr << "an account has the plan " << id << ", which is in no table of this server: it has the limits of " << kSolo << " until that is repaired" << std::endl;
        }
    }

    return *plan_row(kSolo);
}

/**
 * Get a plan as it stands in the table
 */
std::optional<Plan> ansekai::auth::plan_row(std::string_view id)
{
    auto plans = table();
    auto plan = std::ranges::find(*plans, id, &Plan::id);

    return plan == plans->end() ? std::nullopt : std::optional(*plan);
}

/**
 * Get every plan of the table
 */
std::vector<Plan> ansekai::auth::all_plans()
{
    return *table();
}

/**
 * Get the plans that aren't deleted
 */
std::vector<Plan> ansekai::auth::living_plans()
{
    auto plans = all_plans();

    std::erase_if(plans, [](const Plan &plan) { return plan.deleted.has_value(); });

    return plans;
}

/**
 * Get the plans that are sold
 */
std::vector<Plan> ansekai::auth::sold_plans()
{
    auto plans = living_plans();

    std::erase_if(plans, [](const Plan &plan) { return plan.stopped.has_value(); });

    return plans;
}

/**
 * The name of a plan
 */
std::string ansekai::auth::plan_label(std::string_view id)
{
    if (id == kUnlimited)
    {
        return unlimited_plan().name;
    }

    auto plan = plan_row(id);

    return plan ? plan->name : std::string(id);
}

/**
 * Where a plan stands among the others
 */
std::pair<int64_t, std::string> ansekai::auth::plan_rank(std::string_view id)
{
    auto plan = plan_row(id);

    return plan ? std::pair(plan->cents, plan->id) : std::pair(int64_t{-1}, std::string());
}

/**
 * Is this one of the three plans every server has
 */
bool ansekai::auth::part_of_the_build(std::string_view id)
{
    return std::ranges::contains(kOfTheBuild, id);
}

/**
 * Can the admin give this plan
 */
bool ansekai::auth::choosable_plan(std::string_view id)
{
    auto plan = plan_row(id);

    return plan && !plan->deleted;
}

/**
 * Can an account take this plan by itself
 */
bool ansekai::auth::sellable_plan(std::string_view id)
{
    auto plan = plan_row(id);

    return plan && !plan->deleted && !plan->stopped;
}

/**
 * Does this plan cost something
 */
bool ansekai::auth::paid_plan(std::string_view id)
{
    auto plan = plan_row(id);

    return plan && plan->cents > 0;
}

/**
 * A plan as JSON
 */
json ansekai::auth::plan_json(const Plan &plan)
{
    return {{"id", plan.id},
            {"name", plan.name},
            {"note", {{"en", plan.note_en}, {"tr", plan.note_tr}}},
            {"cents", plan.cents},
            {"featured", plan.featured},
            {"sold", !plan.stopped && !plan.deleted},
            {"limits",
             {{"games", plan.game_limit ? json(*plan.game_limit) : json(nullptr)},
              {"storageBytes", plan.storage_bytes},
              {"loops", plan.max_loops},
              {"tickRate", plan.max_tick_rate},
              {"runs", plan.included_runs},
              {"maxFileBytes", plan.max_file_size},
              {"cacheMemoryBytes", plan.cache_memory},
              {"cacheDiskBytes", plan.cache_disk},
              {"rooms", plan.max_rooms},
              {"roomTickRate", plan.max_room_tick_rate},
              {"roomRegions", plan.max_room_regions},
              {"includedCents", plan.included_cents},
              {"mailAccounts", plan.mail_accounts ? json(*plan.mail_accounts) : json(nullptr)},
              {"mailsADay", plan.mail_day}}}};
}

/**
 * The time a plan has on the threads of a server, as JSON
 */
json ansekai::auth::budgets_json(const Plan &plan)
{
    return {{"loopMs", plan.loop_budget_ms}, {"roomMs", plan.room_budget_ms}};
}

/**
 * Plans as JSON
 */
json ansekai::auth::plans_json(const std::vector<Plan> &plans)
{
    json list = json::array();

    for (const Plan &plan : plans)
    {
        list.push_back(plan_json(plan));
    }

    return list;
}

/**
 * Read limits and budgets into a plan
 */
std::string ansekai::auth::check_limits(const json &limits, const json &budgets, Plan &plan)
{
    auto number = [&limits](const char *name, int64_t least, int64_t most, auto &into) { return read_number(limits, name, least, most, into); };

    if (!read_limit(limits, "games", 1, kMostGames, plan.game_limit))
    {
        return "games";
    }

    if (!number("storageBytes", kMegabyte, kMostStorage, plan.storage_bytes))
    {
        return "storageBytes";
    }

    if (!number("loops", 1, kMostLoops, plan.max_loops))
    {
        return "loops";
    }

    if (!number("tickRate", 1, kMostTickRate, plan.max_tick_rate))
    {
        return "tickRate";
    }

    // Like the use included, see below: nobody pays for less than what is free
    if (!number("runs", plan_row(kSolo)->included_runs, kMostRuns, plan.included_runs))
    {
        return "runs";
    }

    // Files and the cache on disk are part of the cloud saves, neither can be larger than all of them
    if (!number("maxFileBytes", kMegabyte, std::min(kMostFile, plan.storage_bytes), plan.max_file_size))
    {
        return "maxFileBytes";
    }

    if (!number("cacheMemoryBytes", kMegabyte, kMostCacheMemory, plan.cache_memory))
    {
        return "cacheMemoryBytes";
    }

    if (!number("cacheDiskBytes", kMegabyte, plan.storage_bytes, plan.cache_disk))
    {
        return "cacheDiskBytes";
    }

    if (!number("rooms", 1, kMostRooms, plan.max_rooms))
    {
        return "rooms";
    }

    // Rooms tick at a power of two
    if (!number("roomTickRate", 1, kMostRoomTickRate, plan.max_room_tick_rate) || (plan.max_room_tick_rate & (plan.max_room_tick_rate - 1)) != 0)
    {
        return "roomTickRate";
    }

    if (!number("roomRegions", 1, kMostRegions, plan.max_room_regions))
    {
        return "roomRegions";
    }

    // Never below solo: the best plan of a month is the one with the most credit, and who paid for one would be billed as solo
    if (!number("includedCents", plan_row(kSolo)->included_cents, kMostIncluded, plan.included_cents))
    {
        return "includedCents";
    }

    if (!read_limit(limits, "mailAccounts", 1, kMostMailAccounts, plan.mail_accounts))
    {
        return "mailAccounts";
    }

    if (!number("mailsADay", 0, kMostMails, plan.mail_day))
    {
        return "mailsADay";
    }

    if (!read_number(budgets, "loopMs", kLeastLoopBudget, kMostLoopBudget, plan.loop_budget_ms))
    {
        return "loopMs";
    }

    return read_number(budgets, "roomMs", kLeastRoomBudget, kMostRoomBudget, plan.room_budget_ms) ? "" : "roomMs";
}

/**
 * Read the plans of the database
 */
std::vector<Plan> ansekai::auth::read_plans(db::Database &database, bool hold)
{
    std::vector<Plan> plans;
    auto number = [](const db::Value &value) { return value ? std::optional<int>(std::stoi(*value)) : std::nullopt; };
    auto moment = [](const db::Value &value) { return value ? std::optional<int64_t>(std::stoll(*value)) : std::nullopt; };

    for (const auto &row : database.query(std::string("SELECT id, name, note_en, note_tr, price_cents, featured, extract(epoch FROM stopped_at)::bigint, extract(epoch FROM deleted_at)::bigint, games, "
                                                      "storage_bytes, loops, loop_ticks, loop_budget_ms, runs, file_bytes, cache_memory_bytes, cache_disk_bytes, room_ticks, rooms, room_budget_ms, "
                                                      "room_regions, included_cents, mail_accounts, mails_a_day FROM plans ORDER BY price_cents, id") +
                                          (hold ? " FOR UPDATE" : "")))
    {
        plans.push_back({.id = *row[0], .name = *row[1], .note_en = *row[2], .note_tr = *row[3], .cents = std::stoll(*row[4]), .featured = *row[5] == "t", .stopped = moment(row[6]),
                         .deleted = moment(row[7]), .game_limit = number(row[8]), .storage_bytes = std::stoll(*row[9]), .max_loops = std::stoi(*row[10]), .max_tick_rate = std::stoi(*row[11]),
                         .loop_budget_ms = std::stoi(*row[12]), .included_runs = std::stoll(*row[13]), .max_file_size = std::stoll(*row[14]), .cache_memory = std::stoll(*row[15]),
                         .cache_disk = std::stoll(*row[16]), .max_room_tick_rate = std::stoi(*row[17]), .max_rooms = std::stoi(*row[18]), .room_budget_ms = std::stoi(*row[19]),
                         .max_room_regions = std::stoi(*row[20]), .included_cents = std::stoll(*row[21]), .mail_accounts = number(row[22]), .mail_day = std::stoi(*row[23])});
    }

    return plans;
}

/**
 * Read the plans of the database into memory
 */
void ansekai::auth::load_plans(db::Database &database)
{
    // One after the other: a look from before a change never replaces the one from after it
    static std::mutex loading;
    std::scoped_lock turn(loading);

    set_plans(read_plans(database));
}

/**
 * Put plans into memory
 */
void ansekai::auth::set_plans(std::vector<Plan> plans)
{
    // Every account falls back to solo, a table somebody emptied by hand doesn't take it away
    if (!std::ranges::contains(plans, kSolo, &Plan::id))
    {
        plans.push_back(plans_of_the_build().front());
    }

    std::ranges::sort(plans, {}, [](const Plan &plan) { return std::pair(plan.cents, plan.id); });

    auto next = std::make_shared<const std::vector<Plan>>(std::move(plans));
    std::scoped_lock lock(mutex);

    current = std::move(next);
}

/**
 * Give everyone the unlimited plan or stop it
 */
void ansekai::auth::set_everyone_unlimited(bool unlimited)
{
    unlimited_for_everyone = unlimited;
}

bool ansekai::auth::everyone_unlimited()
{
    return unlimited_for_everyone;
}
