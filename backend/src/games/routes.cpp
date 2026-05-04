#include "anteiku/games/routes.hpp"

#include "anteiku/auth/plans.hpp"
#include "anteiku/auth/routes.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/games/games.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

/**
 * Usings
 */
using anteiku::games::ChangePlan;
using anteiku::games::CreateGame;
using anteiku::games::Game;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxNameSize = 60;

namespace
{
    json game_json(const Game &game)
    {
        return {{"id", game.id}, {"name", game.name}, {"genre", game.genre}, {"createdAt", game.created_at}};
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // Cut the spaces around a name, a name with control characters gives empty text
    std::string clean_name(const std::string &name)
    {
        auto first = name.find_first_not_of(' ');

        if (first == std::string::npos || std::ranges::any_of(name, [](unsigned char letter) { return letter < 32 || letter == 127; }))
        {
            return "";
        }

        return name.substr(first, name.find_last_not_of(' ') - first + 1);
    }

    Response list(const Request &request)
    {
        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        json games = json::array();

        for (const Game &game : anteiku::games::list_games(anteiku::db::thread_connection(), user->id))
        {
            games.push_back(game_json(game));
        }

        return {.body = json{{"games", games}}.dump()};
    }

    Response create(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string name = clean_name(text_field(body, "name"));
        std::string genre = text_field(body, "genre");

        if (name.empty() || name.size() > kMaxNameSize)
        {
            return error_response(400, "invalid_name");
        }

        if (!anteiku::games::known_genre(genre))
        {
            return error_response(400, "invalid_genre");
        }

        Game game;

        switch (anteiku::games::create_game(anteiku::db::thread_connection(), user->id, name, genre, game))
        {
        case CreateGame::NameTaken:
            return error_response(409, "name_taken");
        case CreateGame::LimitReached:
            return error_response(403, "game_limit");
        case CreateGame::Done:
            break;
        }

        return {.status = 201, .body = json{{"game", game_json(game)}}.dump()};
    }

    Response set_plan(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string plan = text_field(body, "plan");

        if (!anteiku::auth::find_plan(plan))
        {
            return error_response(400, "invalid_plan");
        }

        if (anteiku::games::change_plan(anteiku::db::thread_connection(), user->id, plan) == ChangePlan::TooManyGames)
        {
            return error_response(409, "too_many_games");
        }

        return {.body = json{{"plan", plan}}.dump()};
    }
} // namespace

/**
 * Add the routes of /api/games and /api/plan
 */
void anteiku::games::add_routes(Router &router)
{
    router.add("GET", "/api/games", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/games", [](const Request &request) { return create(request); }, RouteMode::Blocking);
    router.add("POST", "/api/plan", [](const Request &request) { return set_plan(request); }, RouteMode::Blocking);
}
