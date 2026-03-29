#include "anteiku/players/routes.hpp"

#include "anteiku/auth/accounts.hpp"
#include "anteiku/auth/routes.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/players/players.hpp"

#include <nlohmann/json.hpp>

#include <string>

/**
 * Usings
 */
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using anteiku::players::GameAccess;
using anteiku::players::Player;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kBearer = "Bearer ";
constexpr std::size_t kMinPasswordSize = 8;
constexpr std::size_t kMaxPasswordSize = 128;

namespace
{
    json player_json(const Player &player)
    {
        return {{"id", player.id}, {"email", player.email}};
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<GameAccess> access_of(const Request &request)
    {
        std::string_view key = request.header("X-Anteiku-Key");

        return key.empty() ? std::nullopt : anteiku::players::find_access(anteiku::db::thread_connection(), key);
    }

    // Get the token after Bearer, it is empty if the header has another form
    std::string_view bearer_token(const Request &request)
    {
        std::string_view header = request.header("Authorization");

        return header.starts_with(kBearer) ? header.substr(kBearer.size()) : std::string_view();
    }

    Response signed_in(const Player &player, int status)
    {
        std::string token = anteiku::players::create_session(anteiku::db::thread_connection(), player.id);

        return {.status = status, .body = json{{"player", player_json(player)}, {"token", token}}.dump()};
    }

    Response register_player(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = access_of(request);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (!access->email_password)
        {
            return error_response(403, "method_disabled");
        }

        std::string email = anteiku::auth::normalize_email(text_field(body, "email"));
        std::string password = text_field(body, "password");

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        if (password.size() < kMinPasswordSize || password.size() > kMaxPasswordSize)
        {
            return error_response(400, "invalid_password");
        }

        auto player = anteiku::players::create_player(anteiku::db::thread_connection(), access->game_id, email, password);

        if (!player)
        {
            return error_response(409, "email_taken");
        }

        return signed_in(*player, 201);
    }

    Response login(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = access_of(request);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (!access->email_password)
        {
            return error_response(403, "method_disabled");
        }

        std::string email = anteiku::auth::normalize_email(text_field(body, "email"));
        std::string password = text_field(body, "password");

        // A long password would only make the hash slower
        if (password.size() > kMaxPasswordSize)
        {
            return error_response(401, "invalid_credentials");
        }

        auto player = anteiku::players::verify_player(anteiku::db::thread_connection(), access->game_id, email, password);

        if (!player)
        {
            return error_response(401, "invalid_credentials");
        }

        return signed_in(*player, 200);
    }

    Response me(const Request &request)
    {
        auto access = access_of(request);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        auto player = anteiku::players::session_player(anteiku::db::thread_connection(), access->game_id, bearer_token(request));

        if (!player)
        {
            return error_response(401, "not_signed_in");
        }

        return {.body = json{{"player", player_json(*player)}}.dump()};
    }

    Response logout(const Request &request)
    {
        auto access = access_of(request);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        anteiku::players::delete_session(anteiku::db::thread_connection(), access->game_id, bearer_token(request));

        return {.body = "{}"};
    }
} // namespace

/**
 * Add the routes of /api/players
 */
void anteiku::players::add_routes(Router &router)
{
    router.add("POST", "/api/players/register", [](const Request &request) { return register_player(request); }, RouteMode::Blocking);
    router.add("POST", "/api/players/login", [](const Request &request) { return login(request); }, RouteMode::Blocking);
    router.add("POST", "/api/players/logout", [](const Request &request) { return logout(request); }, RouteMode::Blocking);
    router.add("GET", "/api/players/me", [](const Request &request) { return me(request); }, RouteMode::Blocking);
}
