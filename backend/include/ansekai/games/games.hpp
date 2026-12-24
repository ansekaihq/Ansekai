#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/response.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A game is stopped when it was deleted, is locked by the game limit of its plan or its account is held, a hold whose time passed counts as active
// The arguments are the names of the games and users tables in the query
#define ANSEKAI_GAME_STOPPED(game, user)                                                                                                  \
    "(" game ".deleted_at IS NOT NULL OR " game ".locked_at IS NOT NULL OR (" user ".status <> 'active' AND (" user ".status_until IS NULL OR " user ".status_until > now())))"

namespace ansekai::games
{
    struct Game
    {
        std::string id;
        std::string name;
        std::string created_at; // ISO 8601 in UTC
        std::string home;       // The member that holds it, for life
        std::string region;
        std::string state;      // Pending until the home of a game on another server wrote it too
        bool locked = false;    // Over the game limit of the plan: stopped, its settings can't be changed
    };

    // Result of creating a game
    enum class CreateGame
    {
        Done,
        NameTaken,
        LimitReached
    };

    // Result of moving an account to another plan
    enum class ChangePlan
    {
        Done,
        TooManyGames, // The account has more games than the new plan allows
        TooMuchData   // The saved values are bigger than the new plan allows
    };

    // Get the games of an account, the newest one first
    std::vector<Game> list_games(db::Database &database, const std::string &owner_id);

    // Create a game if the plan of the account has room for it
    CreateGame create_game(db::Database &database, const std::string &owner_id, const std::string &name,
                           Game &game);

    // Delete what a game kept: players, saves, realtime values, files, plugins and loops
    // The record of the game and its usage stay for the bills, files go to the trash of Storage
    // It goes on until the time given and gives false when something is left, a later call goes on from there
    bool purge_game(db::Database &database, const std::string &game_id, std::chrono::steady_clock::time_point until = std::chrono::steady_clock::time_point::max());

    // Lock the games above the game limit of the plan of an account, the ones the owner picked, then the oldest ones, stay open, and let go the ones that fit again
    // Gives whether a lock changed, the account then has a new revision so its homes hear it; the caller cuts or lets back the clients
    bool apply_game_limit(db::Database &database, const std::string &owner_id);

    // The same, and what follows on this server: the loops of a locked game stop and its clients are cut, the ones let go can play again
    void enforce_game_limit(db::Database &database, const std::string &owner_id);

    // Nothing new goes into a game its plan has no room for or whose account is held, empty means that it may
    std::optional<http::Response> refuse_stopped(db::Database &database, const std::string &game_id);

    // Move an account to a plan, the plan must exist
    ChangePlan change_plan(db::Database &database, const std::string &owner_id, std::string_view plan_id);
} // namespace ansekai::games
