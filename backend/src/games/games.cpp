#include "anteiku/games/games.hpp"

#include "anteiku/auth/plans.hpp"
#include "anteiku/usage/usage.hpp"

#include <algorithm>
#include <array>
#include <charconv>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::db::DatabaseError;
using anteiku::db::Row;
using anteiku::db::Transaction;
using anteiku::games::ChangePlan;
using anteiku::games::CreateGame;
using anteiku::games::Game;

/**
 * Constants
 */
constexpr std::array<std::string_view, 12> kGenres = {"Action",  "Adventure", "Battle royale", "Card game", "Fighting", "MMO",
                                                      "Racing",  "RPG",       "Sandbox",       "Strategy",  "Survival", "Other"};

#define ANTEIKU_GAME_COLUMNS "id, name, genre, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), home, region, state"

namespace
{
    Game game_from(const Row &row)
    {
        return {*row[0], *row[1], *row[2], *row[3], *row[4], *row[5], *row[6]};
    }

    // Lock the account and count its games, two requests can't both take the last free place
    int locked_game_count(Database &database, const std::string &owner_id, std::string &plan_id)
    {
        plan_id = *database.query("SELECT plan FROM users WHERE id = $1 FOR UPDATE", {owner_id}).front()[0];

        std::string text = *database.query("SELECT count(*) FROM games WHERE owner_id = $1", {owner_id}).front()[0];
        int count = 0;

        std::from_chars(text.data(), text.data() + text.size(), count);

        return count;
    }
} // namespace

/**
 * Check a genre against the list that the panel offers
 */
bool anteiku::games::known_genre(std::string_view genre)
{
    return std::ranges::contains(kGenres, genre);
}

/**
 * Get the games of an account
 */
std::vector<Game> anteiku::games::list_games(Database &database, const std::string &owner_id)
{
    auto rows = database.query("SELECT " ANTEIKU_GAME_COLUMNS " FROM games WHERE owner_id = $1 ORDER BY created_at DESC", {owner_id});

    std::vector<Game> games;

    for (const Row &row : rows)
    {
        games.push_back(game_from(row));
    }

    return games;
}

/**
 * Create a game if the plan of the account has room for it
 */
CreateGame anteiku::games::create_game(Database &database, const std::string &owner_id, const std::string &name,
                                       const std::string &genre, Game &game)
{
    Transaction transaction(database);

    std::string plan_id;
    int count = locked_game_count(database, owner_id, plan_id);
    auto limit = anteiku::auth::find_plan(plan_id)->game_limit;

    if (limit && count >= *limit)
    {
        return CreateGame::LimitReached;
    }

    try
    {
        auto rows = database.query("INSERT INTO games (owner_id, name, genre) VALUES ($1, $2, $3) RETURNING " ANTEIKU_GAME_COLUMNS,
                                   {owner_id, name, genre});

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

    transaction.commit();

    return CreateGame::Done;
}

/**
 * Move an account to a plan
 */
ChangePlan anteiku::games::change_plan(Database &database, const std::string &owner_id, std::string_view plan_id)
{
    Transaction transaction(database);

    std::string current;
    int count = locked_game_count(database, owner_id, current);
    auto limit = anteiku::auth::find_plan(plan_id)->game_limit;

    if (limit && count > *limit)
    {
        return ChangePlan::TooManyGames;
    }

    // The row of the account is locked, no write can slip in here
    // Games on other servers count too, with what their servers reported last
    const auto used = anteiku::usage::account_totals(database, owner_id);
    const auto plan = *anteiku::auth::find_plan(plan_id);

    if (used.storage > plan.storage_bytes || used.files > plan.file_bytes)
    {
        return ChangePlan::TooMuchData;
    }

    database.query("UPDATE users SET plan = $1 WHERE id = $2", {std::string(plan_id), owner_id});
    transaction.commit();

    return ChangePlan::Done;
}
