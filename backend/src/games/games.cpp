#include "ansekai/games/games.hpp"

#include "ansekai/auth/plan_store.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/jams/jams.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <format>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::games::ChangePlan;
using ansekai::games::CreateGame;
using ansekai::games::Game;

/**
 * Constants
 */
#define ANSEKAI_GAME_COLUMNS                                                                                                              \
    "id, name, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), home, region, state, locked_at IS NOT NULL, " \
    "(SELECT j.name FROM jam_members m JOIN jams j ON j.id = m.jam_id WHERE m.game_id = games.id AND m.removed_at IS NULL AND j.ends_at > now())"

constexpr int kPurgeStep = 1000; // Rows a statement deletes, a second of work at most

namespace
{
    Game game_from(const Row &row)
    {
        return {*row[0], *row[1], *row[2], *row[3], *row[4], *row[5], *row[6] == "t", row[7].value_or("")};
    }
} // namespace

/**
 * Count the games of the plan of an account
 */
int ansekai::games::plan_game_count(Database &database, const std::string &owner_id)
{
    std::string text = *database.query("SELECT count(*) FROM games WHERE owner_id = $1 AND deleted_at IS NULL AND NOT " ANSEKAI_GAME_OF_A_JAM("games"), {owner_id}).front()[0];
    int count = 0;

    std::from_chars(text.data(), text.data() + text.size(), count);

    return count;
}

/**
 * Lock the account and count
 */
int ansekai::games::locked_game_count(Database &database, const std::string &owner_id, std::string &plan_id)
{
    plan_id = *database.query("SELECT plan FROM users WHERE id = $1 FOR UPDATE", {owner_id}).front()[0];

    return plan_game_count(database, owner_id);
}

/**
 * Get the games of an account
 */
std::vector<Game> ansekai::games::list_games(Database &database, const std::string &owner_id)
{
    auto rows = database.query("SELECT " ANSEKAI_GAME_COLUMNS " FROM games WHERE owner_id = $1 AND deleted_at IS NULL ORDER BY created_at DESC", {owner_id});

    std::vector<Game> games;

    for (const Row &row : rows)
    {
        games.push_back(game_from(row));
    }

    return games;
}

/**
 * Create a game if the plan of the account or the place of a jam has room for it
 */
CreateGame ansekai::games::create_game(Database &database, const std::string &owner_id, const std::string &name, const std::string &jam,
                                       Game &game)
{
    Transaction transaction(database);

    std::string plan_id;
    int count = locked_game_count(database, owner_id, plan_id);
    auto limit = ansekai::auth::plan_or_free(plan_id).game_limit;

    auto place = jam.empty() ? std::nullopt : ansekai::jams::place_of(database, owner_id, jam);

    if (!jam.empty() && !place)
    {
        return CreateGame::UnknownJam;
    }

    if (place && !place->game_id.empty())
    {
        return CreateGame::JamPlaceTaken;
    }

    if (!place && limit && count >= *limit)
    {
        return CreateGame::LimitReached;
    }

    try
    {
        auto rows = database.query("INSERT INTO games (owner_id, name) VALUES ($1, $2) RETURNING " ANSEKAI_GAME_COLUMNS, {owner_id, name});

        game = game_from(rows.front());
    }
    catch (const DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return CreateGame::NameTaken;
        }

        throw;
    }

    // Its limits are there from the start, its home hears them with the game
    if (place)
    {
        ansekai::jams::put(database, owner_id, place->jam_id, game.id);
        ansekai::jams::write_limits(database, game.id);
        game.jam = place->jam_name;
    }

    transaction.commit();

    return CreateGame::Done;
}

/**
 * Move an account to a plan
 */
ChangePlan ansekai::games::change_plan(Database &database, const std::string &owner_id, std::string_view plan_id)
{
    Transaction transaction(database);

    // Held before the account, so the admin can't delete it while somebody moves to it
    if (!ansekai::auth::plan_store::hold(database, std::string(plan_id)))
    {
        return ChangePlan::UnknownPlan;
    }

    std::string current;
    int count = locked_game_count(database, owner_id, current);
    const auto plan = ansekai::auth::plan_or_free(plan_id);

    if (plan.game_limit && count > *plan.game_limit)
    {
        return ChangePlan::TooManyGames;
    }

    // The row of the account is locked, no write can slip in here
    // Games on other servers count too, with what their servers reported last
    const auto used = ansekai::usage::account_totals(database, owner_id);

    if (used.total() > plan.storage_bytes)
    {
        return ChangePlan::TooMuchData;
    }

    database.query("UPDATE users SET plan = $1, account_revision = account_revision + 1 WHERE id = $2", {std::string(plan_id), owner_id});
    transaction.commit();

    return ChangePlan::Done;
}

/**
 * Lock the games above the game limit of the plan of an account
 */
bool ansekai::games::apply_game_limit(Database &database, const std::string &owner_id)
{
    Transaction transaction(database);

    std::string plan_id;

    locked_game_count(database, owner_id, plan_id);

    auto plan = ansekai::auth::find_plan(plan_id);

    // Nothing is locked for a plan this server doesn't know, that is a mistake of the server and not of the account
    if (!plan)
    {
        return false;
    }

    auto limit = plan->game_limit;
    bool changed = false;
    int index = 0;

    for (const auto &row : database.query("SELECT id, locked_at IS NOT NULL, " ANSEKAI_GAME_OF_A_JAM("games") " FROM games WHERE owner_id = $1 AND deleted_at IS NULL ORDER BY preferred_at DESC NULLS LAST, created_at, id", {owner_id}))
    {
        bool locked = *row[2] == "f" && limit && index++ >= *limit;

        if (locked != (*row[1] == "t"))
        {
            database.query(locked ? "UPDATE games SET locked_at = now() WHERE id = $1" : "UPDATE games SET locked_at = NULL WHERE id = $1", {*row[0]});
            changed = true;
        }
    }

    if (changed)
    {
        database.query("UPDATE users SET account_revision = account_revision + 1 WHERE id = $1", {owner_id});
    }

    transaction.commit();

    return changed;
}

/**
 * Delete what a game kept
 */
bool ansekai::games::purge_game(Database &database, const std::string &game_id, std::chrono::steady_clock::time_point until)
{
    // Children first, the usage of every month and the counters of the game stay. The versions of a world go with it, the last one of a file sends it
    // to the trash of the files and the sweep removes it from Kura
    // The tests look whether a table of games is missing here
    static constexpr std::array<std::string_view, 38> kTables = {"storage_files", "storage_folders", "room_logs", "cheat_logs", "rooms", "room_templates", "worlds", "player_data", "player_codes", "mail_refusals", "mail_links", "players", "realtime_changes",
                                                                "realtime_nodes", "realtime_games", "plugin_handlers", "plugin_logs", "plugins",
                                                                "loop_logs", "loops", "game_modules", "game_auth_methods", "game_tokens",
                                                                "content_versions", "content_texts", "content_config", "content_settings", "deploy_keys", "data_leases", "room_writes",
                                                                "game_mails", "game_mail_accounts",
                                                                "mail_template_versions", "mail_template_names", "mail_looks", "mail_code_designs", "mail_templates", "mail_images"};

    // A few rows at a time, each step on its own: a big game in one statement would hold the row of its account and a place in the database for minutes,
    // and one that didn't end in time would start over forever. What is gone stays gone, the next call goes on after it
    for (std::string_view table : kTables)
    {
        std::string step = std::format("WITH gone AS (DELETE FROM {0} WHERE ctid = ANY(ARRAY(SELECT ctid FROM {0} WHERE game_id = $1 LIMIT {1})) RETURNING 1) "
                                       "SELECT count(*) FROM gone",
                                       table, kPurgeStep);

        while (*ansekai::db::again_on_deadlock([&] { return database.query(step, {game_id}); }).front()[0] != "0")
        {
            if (std::chrono::steady_clock::now() >= until)
            {
                return false;
            }
        }
    }

    database.query("UPDATE games SET purged_at = now() WHERE id = $1", {game_id});

    return true;
}

/**
 * Refuse what is new in a stopped game
 */
std::optional<ansekai::http::Response> ansekai::games::refuse_stopped(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT g.locked_at IS NOT NULL, " ANSEKAI_GAME_STOPPED("g", "u") ", to_char(u.status_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
                               "FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1",
                               {game_id});

    if (rows.empty() || *rows.front()[1] == "f")
    {
        return std::nullopt;
    }

    if (*rows.front()[0] == "t")
    {
        return ansekai::http::error_response(423, "game_locked");
    }

    const auto &until = rows.front()[2];

    return ansekai::http::Response{.status = 403, .body = nlohmann::json{{"error", "account_suspended"}, {"until", until ? nlohmann::json(*until) : nlohmann::json(nullptr)}}.dump()};
}
