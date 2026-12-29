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

// Is the game in the place of a jam that runs. The plan doesn't have to hold it: it isn't counted and isn't locked
// The argument is the name of the games table in the query. Whoever changes a place holds the row of the account
#define ANSEKAI_GAME_OF_A_JAM(game)                                                                                                       \
    "EXISTS (SELECT 1 FROM jam_members place JOIN jams place_jam ON place_jam.id = place.jam_id WHERE place.game_id = " game ".id "           \
    "AND place.removed_at IS NULL AND place_jam.ends_at > now())"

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
        std::string jam;        // The name of the jam whose place it is in, empty for a game of the plan
    };

    // Result of creating a game
    enum class CreateGame
    {
        Done,
        NameTaken,
        LimitReached,
        UnknownJam,   // The account isn't in this jam or it is over
        JamPlaceTaken // Another game is in the place of the jam
    };

    // Result of moving an account to another plan
    enum class ChangePlan
    {
        Done,
        UnknownPlan,  // There is no such plan, or the admin deleted it a moment ago
        TooManyGames, // The account has more games than the new plan allows, those of its jams aren't counted
        TooMuchData   // The saved values are bigger than the new plan allows
    };

    // Get the games of an account, the newest one first
    std::vector<Game> list_games(db::Database &database, const std::string &owner_id);

    // The games the plan of an account has to hold, those in the place of a jam aren't counted
    int plan_game_count(db::Database &database, const std::string &owner_id);

    // The same with the account locked, only inside a transaction: two requests can't both take the last free place
    int locked_game_count(db::Database &database, const std::string &owner_id, std::string &plan_id);

    // Create a game if the plan of the account has room for it. With the short name of a jam it goes into the place that jam gives instead
    CreateGame create_game(db::Database &database, const std::string &owner_id, const std::string &name, const std::string &jam,
                           Game &game);

    // Delete what a game kept: players, saves, realtime values, files, plugins and loops
    // The record of the game and its usage stay for the bills, files go to the trash of Storage
    // It goes on until the time given and gives false when something is left, a later call goes on from there
    bool purge_game(db::Database &database, const std::string &game_id, std::chrono::steady_clock::time_point until = std::chrono::steady_clock::time_point::max());

    // Lock the games above the game limit of the plan of an account, the ones the owner picked, then the oldest ones, stay open, and let go the ones that fit again.
    // A game in the place of a jam stays open
    // Gives whether a lock changed, the account then has a new revision so its homes hear it; the caller cuts or lets back the clients
    bool apply_game_limit(db::Database &database, const std::string &owner_id);

    // The same, and what follows on this server: the loops of a locked game stop and its clients are cut, the ones let go can play again
    void enforce_game_limit(db::Database &database, const std::string &owner_id);

    // Stop the loops and clients of the locked games of an account here, once more if they are stopped already
    void stop_locked_games(db::Database &database, const std::string &owner_id);

    // Nothing new goes into a game its plan has no room for or whose account is held, empty means that it may
    std::optional<http::Response> refuse_stopped(db::Database &database, const std::string &game_id);

    // Move an account to a plan
    ChangePlan change_plan(db::Database &database, const std::string &owner_id, std::string_view plan_id);
} // namespace ansekai::games
