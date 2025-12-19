#pragma once

#include "anteiku/db/database.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace anteiku::games
{
    struct Game
    {
        std::string id;
        std::string name;
        std::string genre;
        std::string created_at; // ISO 8601 in UTC
        std::string home;       // The member that holds it, for life
        std::string region;
        std::string state;      // Pending until the home of a game on another server wrote it too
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

    // Check a genre against the list that the panel offers
    bool known_genre(std::string_view genre);

    // Get the games of an account, the newest one first
    std::vector<Game> list_games(db::Database &database, const std::string &owner_id);

    // Create a game if the plan of the account has room for it
    CreateGame create_game(db::Database &database, const std::string &owner_id, const std::string &name,
                           const std::string &genre, Game &game);

    // Move an account to a plan, the plan must exist
    ChangePlan change_plan(db::Database &database, const std::string &owner_id, std::string_view plan_id);
} // namespace anteiku::games
