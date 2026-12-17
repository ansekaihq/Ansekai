#include "ansekai/content/routes.hpp"

#include "ansekai/auth/routes.hpp"
#include "ansekai/content/content.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <string>

/**
 * Usings
 */
using ansekai::content::Publish;
using ansekai::content::Save;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

namespace
{
    bool is_uuid(std::string_view text)
    {
        if (text.size() != 36)
        {
            return false;
        }

        for (std::size_t index = 0; index < text.size(); index++)
        {
            bool dash = index == 8 || index == 13 || index == 18 || index == 23;

            if (dash ? text[index] != '-' : !std::isxdigit(static_cast<unsigned char>(text[index])))
            {
                return false;
            }
        }

        return true;
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    json field_or_null(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() ? *field : json(nullptr);
    }

    // The etag a client sent back, without its quotes
    std::string_view known_etag(const Request &request)
    {
        std::string_view tag = request.header("If-None-Match");

        if (tag.starts_with("W/"))
        {
            tag.remove_prefix(2);
        }

        return tag.size() >= 2 && tag.front() == '"' && tag.back() == '"' ? tag.substr(1, tag.size() - 2) : tag;
    }

    // The live version in the language of the client, with its etag a game that has it gets 304 and nothing more
    Response client_content(const Request &request)
    {
        auto access = ansekai::players::request_access(request, "content");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = ansekai::players::check_gate(*access, request.peer); stop.status != 0)
        {
            return stop;
        }

        std::string language = request.query_value("language");

        if (!language.empty() && !ansekai::content::valid_language(language))
        {
            // A language of the device in another form, like en_US, is only its first part
            language = language.substr(0, std::min(language.find_first_of("_-"), language.size()));

            for (char &letter : language)
            {
                letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
            }
        }

        auto bundle = ansekai::content::live_bundle(ansekai::db::thread_connection(), access->game_id, language, known_etag(request));

        if (!bundle)
        {
            return error_response(404, "no_content");
        }

        std::vector<std::pair<std::string, std::string>> headers = {{"ETag", "\"" + bundle->etag + "\""}, {"Cache-Control", "no-cache"}};

        if (bundle->body.empty())
        {
            return {.status = 304, .body = "", .headers = std::move(headers)};
        }

        ansekai::usage::meter().add_read(access->game_id, static_cast<int64_t>(bundle->body.size()));

        return {.body = std::move(bundle->body), .headers = std::move(headers)};
    }

    // The game of a request of the panel when the signed in user owns it
    std::optional<std::string> panel_game(const Request &request, const std::string &game)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !is_uuid(game) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game))
        {
            return std::nullopt;
        }

        return game;
    }

    // Read a POST of the panel, the body is empty when the request is wrong and the response says why
    std::optional<json> panel_body(const Request &request, Response &refused)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            refused = error_response(400, "invalid_request");
            return std::nullopt;
        }

        if (!ansekai::auth::request_user(request))
        {
            refused = error_response(401, "not_signed_in");
            return std::nullopt;
        }

        if (!panel_game(request, text_field(body, "gameId")))
        {
            refused = error_response(404, "game_not_found");
            return std::nullopt;
        }

        return body;
    }

    Response panel_draft(const Request &request)
    {
        if (!ansekai::auth::request_user(request))
        {
            return error_response(401, "not_signed_in");
        }

        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        return {.body = ansekai::content::draft(ansekai::db::thread_connection(), *game).dump()};
    }

    Response panel_save(const Request &request)
    {
        Response refused;
        auto body = panel_body(request, refused);

        if (!body)
        {
            return refused;
        }

        std::string game = text_field(*body, "gameId");
        auto &database = ansekai::db::thread_connection();

        switch (ansekai::content::save(database, game, field_or_null(*body, "texts"), field_or_null(*body, "config"), field_or_null(*body, "languages"),
                                       field_or_null(*body, "defaultLanguage")))
        {
        case Save::InvalidKey:
            return error_response(400, "invalid_key_name");
        case Save::InvalidLanguage:
            return error_response(400, "invalid_language");
        case Save::InvalidValue:
            return error_response(400, "invalid_value");
        case Save::TooLarge:
            return error_response(413, "value_too_large");
        case Save::TooManyKeys:
            return error_response(403, "too_many_keys");
        case Save::StorageFull:
            return error_response(403, "storage_full");
        case Save::Done:
            break;
        }

        return {.body = ansekai::content::draft(database, game).dump()};
    }

    Response publish_answer(Publish result)
    {
        switch (result)
        {
        case Publish::Empty:
            return error_response(409, "nothing_to_publish");
        case Publish::TooLarge:
            return error_response(413, "content_too_large");
        case Publish::NoSuchVersion:
            return error_response(404, "version_not_found");
        case Publish::Live:
            return error_response(409, "version_live");
        case Publish::StorageFull:
            return error_response(403, "storage_full");
        case Publish::Done:
            break;
        }

        return {};
    }

    Response panel_publish(const Request &request)
    {
        Response refused;
        auto body = panel_body(request, refused);

        if (!body)
        {
            return refused;
        }

        std::string game = text_field(*body, "gameId");
        auto &database = ansekai::db::thread_connection();
        int version = 0;
        Publish result = ansekai::content::publish(database, game, version);

        return result == Publish::Done ? Response{.body = ansekai::content::draft(database, game).dump()} : publish_answer(result);
    }

    // The version of a body of the panel, empty when it isn't one
    std::optional<int> version_of(const json &body)
    {
        auto version = body.find("version");

        if (version == body.end() || !version->is_number_integer() || version->get<int64_t>() < 1 || version->get<int64_t>() > INT32_MAX)
        {
            return std::nullopt;
        }

        return static_cast<int>(version->get<int64_t>());
    }

    // Rollback and delete take a version and answer the draft again
    Response panel_version(const Request &request, Publish (*change)(ansekai::db::Database &, const std::string &, int))
    {
        Response refused;
        auto body = panel_body(request, refused);

        if (!body)
        {
            return refused;
        }

        auto version = version_of(*body);

        if (!version)
        {
            return error_response(400, "invalid_version");
        }

        std::string game = text_field(*body, "gameId");
        auto &database = ansekai::db::thread_connection();
        Publish result = change(database, game, *version);

        return result == Publish::Done ? Response{.body = ansekai::content::draft(database, game).dump()} : publish_answer(result);
    }

    Response panel_rollback(const Request &request)
    {
        return panel_version(request, ansekai::content::rollback);
    }

    Response panel_delete_version(const Request &request)
    {
        return panel_version(request, ansekai::content::delete_version);
    }
} // namespace

/**
 * Add the routes of /api/content and /api/game/content
 */
void ansekai::content::add_routes(Router &router)
{
    ansekai::players::add_client_route(router, "GET", "/api/content", [](const Request &request) { return client_content(request); });

    router.add("GET", "/api/game/content", [](const Request &request) { return panel_draft(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/content/save", [](const Request &request) { return panel_save(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/content/publish", [](const Request &request) { return panel_publish(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/content/rollback", [](const Request &request) { return panel_rollback(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/content/versions/delete", [](const Request &request) { return panel_delete_version(request); }, RouteMode::Blocking);
}
