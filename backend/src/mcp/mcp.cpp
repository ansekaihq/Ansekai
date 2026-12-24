#include "ansekai/mcp/mcp.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/core/text.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/logs/logs.hpp"
#include "ansekai/oauth/oauth.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Row;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::oauth::Access;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxResultSize = 60 * 1024; // An assistant reads the answer, more than this only fills its context
constexpr std::size_t kMaxQuerySize = 200;
constexpr std::array<std::string_view, 4> kProtocols = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};

constexpr std::string_view kInstructions =
    "Ansekai is a backend for multiplayer games: accounts, saves, realtime data, rooms with server physics and files, for Web, Godot and soon Unity. "
    "Start with list_games to find the game of the user and its id. search_docs and read_doc hold the guides and the SDK reference, read them before "
    "writing client code. Server code is Kumi: Luau plugins, loops and room templates. Save code with save_code, try it with test_code, and only "
    "publish_code when the user wants it live. Tools that change a live game ask the user first.";

namespace
{
    const Router *router = nullptr;

    struct Result
    {
        std::string text;
        bool error = false;
    };

    struct Tool
    {
        std::string_view name;
        std::string_view title;
        std::string_view description;
        std::string_view scope; // Empty when every token may use it
        bool read_only;
        bool destructive;
        json schema;
        std::function<Result(const Request &, const Access &, const json &)> run;
    };

    // The three kinds of server code and where each of them lives in the API
    struct Kind
    {
        std::string_view name;
        std::string_view list;
        std::string_view detail;
        std::string_view id;
        std::string_view base; // The POST routes are this followed by /create, /save and the others
    };

    constexpr std::array<Kind, 3> kKinds = {{
        {"plugin", "/api/game/plugins", "/api/game/plugin", "pluginId", "/api/game/plugins"},
        {"loop", "/api/game/loops", "/api/game/loop", "loopId", "/api/game/loops"},
        {"room", "/api/game/rooms", "/api/game/room-template", "templateId", "/api/game/rooms/templates"},
    }};

    std::string text_arg(const json &args, const char *name)
    {
        auto field = args.find(name);

        return field != args.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::string escaped(std::string_view text)
    {
        constexpr std::string_view kHex = "0123456789ABCDEF";
        std::string out;

        for (unsigned char letter : text)
        {
            if (std::isalnum(letter) || letter == '-' || letter == '_' || letter == '.' || letter == '~')
            {
                out += static_cast<char>(letter);
            }
            else
            {
                out += '%';
                out += kHex[letter >> 4];
                out += kHex[letter & 15];
            }
        }

        return out;
    }

    // Long answers are cut where an assistant still knows they were
    Result clipped(std::string text, bool error = false)
    {
        if (text.size() > kMaxResultSize)
        {
            text = ansekai::core::start_of(text, kMaxResultSize) + "\n... (cut, the answer was longer)";
        }

        return {std::move(text), error};
    }

    // An answer as text, a letter that is none becomes a question mark instead of ending the whole answer
    std::string written(const json &value, int indent = 2)
    {
        return value.dump(indent, ' ', false, json::error_handler_t::replace);
    }

    // Call a route of the panel with the token of the assistant, the route checks the scopes and the games like for any program
    // A refused route answers like a missing game, the scope is checked here first so the assistant learns what to ask the user for
    Result call(const Request &original, std::string_view method, std::string path, std::string query = "", const json &body = nullptr)
    {
        if (!path.starts_with("/api/docs"))
        {
            auto scope = ansekai::oauth::route_scope(method, path);
            auto access = ansekai::oauth::bearer_access(original);

            if (!scope)
            {
                return {"Not allowed: " + std::string(method) + " " + path + " is not a route an assistant can use.", true};
            }

            if (!access || std::ranges::find(access->scopes, *scope) == access->scopes.end())
            {
                return {"Not allowed: this needs the " + std::string(*scope) + " scope, which the user didn't give. They can allow it by connecting the assistant again.", true};
            }
        }

        std::string method_text(method);
        std::string body_text = body.is_null() ? "" : body.dump();
        std::string authorization(original.header("Authorization"));
        Request inner;

        inner.method = method_text;
        inner.path = path;
        inner.query = query;
        inner.body = body_text;
        inner.headers = {{"Authorization", authorization}, {"Content-Type", "application/json"}};
        inner.peer = original.peer;
        inner.secure = original.secure;

        Response response = router->handle(inner);

        if (response.status == 401 || response.status == 403)
        {
            return {"Not allowed: the user didn't give this assistant the scope or the game this needs. They can allow more by connecting again.", true};
        }

        if (response.status >= 400)
        {
            return clipped("Error " + std::to_string(response.status) + ": " + response.body, true);
        }

        return clipped(response.body);
    }

    const Kind *kind_of(const json &args)
    {
        std::string name = text_arg(args, "kind");
        auto kind = std::ranges::find_if(kKinds, [&name](const Kind &item) { return item.name == name; });

        return kind == kKinds.end() ? nullptr : &*kind;
    }

    Result missing(std::string_view what)
    {
        return {"Missing or wrong argument: " + std::string(what), true};
    }

    // The game of the user that this access reaches, for the tools that read the database themselves
    bool owns(const Access &access, const std::string &game)
    {
        // The rest of the tool goes on with the text as it came, so only the way the database writes an id is one
        return ansekai::db::id(game) == game && ansekai::oauth::reaches_game(access, game) &&
               !ansekai::db::thread_connection().query("SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {game, access.user.id}).empty();
    }

    json object_schema(json properties, std::vector<std::string> required)
    {
        return {{"type", "object"}, {"properties", std::move(properties)}, {"required", required}, {"additionalProperties", false}};
    }

    const json kGameId = {{"type", "string"}, {"description", "The id of the game, from list_games"}};
    const json kKind = {{"type", "string"}, {"enum", {"plugin", "loop", "room"}}, {"description", "plugin, loop or room (a room template)"}};
    const json kCodeId = {{"type", "string"}, {"description", "The id of the plugin, loop or room template, from list_code"}};

    // What a room template or a loop takes next to its source, the routes check every value
    const json kSettings = {{"type", "object"},
                            {"description", "Room template: tickRate (1, 2, 4, 8, 16, 32, 64 or 128), maxPlayers, emptyClose and lifetime in seconds, matchSize, matchWait in seconds, "
                                            "playersOpen (lets clients open rooms with rooms.create). Loop: tickRate (1 to 60), only when it is created."},
                            {"properties",
                             {{"tickRate", {{"type", "integer"}}},
                              {"maxPlayers", {{"type", "integer"}}},
                              {"emptyClose", {{"type", "integer"}}},
                              {"lifetime", {{"type", "integer"}}},
                              {"matchSize", {{"type", "integer"}}},
                              {"matchWait", {{"type", "integer"}}},
                              {"playersOpen", {{"type", "boolean"}}}}},
                            {"additionalProperties", false}};

    json with_settings(const json &args, json body)
    {
        if (auto settings = args.find("settings"); settings != args.end() && settings->is_object())
        {
            for (const auto &[key, value] : settings->items())
            {
                body[key] = value;
            }
        }

        return body;
    }

    std::vector<Tool> make_tools()
    {
        std::vector<Tool> tools;

        tools.push_back({"search_docs", "Search the docs", "Search the Ansekai docs: guides, the SDKs of Web and Godot, Kumi and the API. Returns the matching pages with a piece of each.", "", true, false,
                         object_schema({{"query", {{"type", "string"}, {"description", "Words to look for"}}}}, {"query"}),
                         [](const Request &, const Access &, const json &args)
                         {
                             std::string query = text_arg(args, "query");

                             if (query.empty() || query.size() > kMaxQuerySize)
                             {
                                 return missing("query");
                             }

                             // Every word counts on its own, a page with more of them and with them in its title comes first
                             std::vector<std::string> words;
                             std::string lowered = query;

                             std::ranges::transform(lowered, lowered.begin(), [](unsigned char letter) { return std::tolower(letter); });

                             for (std::size_t start = 0; start < lowered.size();)
                             {
                                 std::size_t end = lowered.find_first_of(" \t,.;:?!", start);
                                 std::string word = lowered.substr(start, end == std::string::npos ? std::string::npos : end - start);

                                 if (word.size() >= 2 && words.size() < 8)
                                 {
                                     words.push_back(word);
                                 }

                                 if (end == std::string::npos)
                                 {
                                     break;
                                 }

                                 start = end + 1;
                             }

                             struct Hit
                             {
                                 json page;
                                 int score;
                             };

                             std::vector<Hit> hits;
                             json index = json::array();

                             for (const Row &row : ansekai::db::thread_connection().query("SELECT slug, title, section, body FROM docs WHERE published ORDER BY position, title"))
                             {
                                 std::string title = *row[1] + " " + *row[2];
                                 std::string body = *row[3];
                                 std::string lower = body;
                                 int score = 0;
                                 std::size_t first = std::string::npos;

                                 std::ranges::transform(title, title.begin(), [](unsigned char letter) { return std::tolower(letter); });
                                 std::ranges::transform(lower, lower.begin(), [](unsigned char letter) { return std::tolower(letter); });
                                 index.push_back({{"slug", *row[0]}, {"title", *row[1]}, {"section", *row[2]}});

                                 for (const std::string &word : words)
                                 {
                                     std::size_t at = lower.find(word);

                                     score += (title.find(word) != std::string::npos ? 5 : 0) + (at != std::string::npos ? 2 : 0);
                                     first = std::min(first, at);
                                 }

                                 if (score > 0)
                                 {
                                     std::size_t start = first == std::string::npos || first < 120 ? 0 : first - 120;

                                     // Back to where the letter begins, the piece starts and ends with a whole one
                                     while (start > 0 && (static_cast<unsigned char>(body[start]) & 0xC0) == 0x80)
                                     {
                                         start--;
                                     }

                                     hits.push_back({{{"slug", *row[0]}, {"title", *row[1]}, {"section", *row[2]}, {"piece", ansekai::core::start_of(std::string_view(body).substr(start), 400)}},
                                                     score});
                                 }
                             }

                             std::ranges::stable_sort(hits, [](const Hit &first, const Hit &second) { return first.score > second.score; });

                             json pages = json::array();

                             for (std::size_t index = 0; index < hits.size() && index < 8; index++)
                             {
                                 pages.push_back(hits[index].page);
                             }

                             // Nothing matched: every page, so the assistant picks one to read
                             if (pages.empty())
                             {
                                 return clipped(written(json{{"pages", json::array()}, {"note", "No page has these words, here are all of them."}, {"all", index}}));
                             }

                             return clipped(written(json{{"pages", pages}}));
                         }});

        tools.push_back({"read_doc", "Read a page of the docs", "Read a whole page of the docs in Markdown by its slug, from search_docs.", "", true, false,
                         object_schema({{"slug", {{"type", "string"}, {"description", "The slug of the page"}}}}, {"slug"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string slug = text_arg(args, "slug");

                             return slug.empty() ? missing("slug") : call(request, "GET", "/api/docs/page", "slug=" + escaped(slug));
                         }});

        tools.push_back({"list_games", "List games", "List the games this assistant may work on, with their ids.", "games:read", true, false, object_schema(json::object(), {}),
                         [](const Request &, const Access &access, const json &)
                         {
                             json games = json::array();

                             for (const Row &row : ansekai::db::thread_connection().query(
                                      "SELECT id, name, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD') FROM games WHERE owner_id = $1 AND deleted_at IS NULL ORDER BY created_at",
                                      {access.user.id}))
                             {
                                 if (ansekai::oauth::reaches_game(access, *row[0]))
                                 {
                                     games.push_back({{"id", *row[0]}, {"name", *row[1]}, {"created", *row[2]}});
                                 }
                             }

                             return clipped(written(json{{"games", games}}));
                         }});

        tools.push_back({"get_game", "Get a game", "The settings of a game: its modules, auth, keys of its SDKs and limits.", "games:read", true, false, object_schema({{"gameId", kGameId}}, {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");

                             return game.empty() ? missing("gameId") : call(request, "GET", "/api/game", "id=" + escaped(game));
                         }});

        tools.push_back({"create_game", "Create a game", "Make a new game on the account. Only works when the user allowed every game.", "games:write", false, false,
                         object_schema({{"name", {{"type", "string"}, {"description", "Its name"}}}, {"region", {{"type", "string"}, {"description", "Where it runs, empty for the default"}}}}, {"name"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string name = text_arg(args, "name");

                             return name.empty() ? missing("name") : call(request, "POST", "/api/games", "", {{"name", name}, {"region", text_arg(args, "region")}});
                         }});

        tools.push_back({"list_code", "List server code", "List the Kumi plugins, loops or room templates of a game with their live and saved versions, and the newest log lines.", "code:read", true, false,
                         object_schema({{"gameId", kGameId}, {"kind", kKind}}, {"gameId", "kind"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");

                             return !kind || game.empty() ? missing("gameId or kind") : call(request, "GET", std::string(kind->list), "id=" + escaped(game));
                         }});

        tools.push_back({"read_code", "Read server code",
                         "Read a plugin, loop or room template: its saved Luau source, versions and settings. The Kumi graph of code drawn on the panel is large and left out unless withGraph is true.",
                         "code:read", true, false,
                         object_schema({{"gameId", kGameId}, {"kind", kKind}, {"id", kCodeId}, {"withGraph", {{"type", "boolean"}, {"description", "Also return the Kumi graph"}}}}, {"gameId", "kind", "id"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");
                             std::string id = text_arg(args, "id");

                             if (!kind || game.empty() || id.empty())
                             {
                                 return missing("gameId, kind or id");
                             }

                             Result result = call(request, "GET", std::string(kind->detail), "id=" + escaped(game) + "&" + std::string(kind->id) + "=" + escaped(id));
                             auto graph = args.find("withGraph");

                             if (result.error || (graph != args.end() && graph->is_boolean() && graph->get<bool>()))
                             {
                                 return result;
                             }

                             json answer = ansekai::core::parse_json(result.text);

                             if (!answer.is_object())
                             {
                                 return result;
                             }

                             for (auto &[key, item] : answer.items())
                             {
                                 if (item.is_object() && item.contains("graph") && !item["graph"].is_null())
                                 {
                                     item["graph"] = "left out, read_code with withGraph true returns it";
                                 }
                             }

                             return clipped(written(answer));
                         }});

        tools.push_back({"create_code", "Create server code",
                         "Make a new plugin, loop or room template with its first Luau source. It is saved, not live. A new room template has tickRate 8 and playersOpen false: "
                         "turn playersOpen on in settings when clients open rooms with rooms.create.",
                         "code:write", false, false,
                         object_schema({{"gameId", kGameId}, {"kind", kKind}, {"name", {{"type", "string"}, {"description", "Its name"}}}, {"source", {{"type", "string"}, {"description", "The Luau source"}}}, {"settings", kSettings}},
                                       {"gameId", "kind", "name"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");

                             if (!kind || game.empty() || text_arg(args, "name").empty())
                             {
                                 return missing("gameId, kind or name");
                             }

                             return call(request, "POST", std::string(kind->base) + "/create", "", with_settings(args, {{"gameId", game}, {"name", text_arg(args, "name")}, {"source", text_arg(args, "source")}}));
                         }});

        tools.push_back({"save_code", "Save server code",
                         "Save a new Luau source of a plugin, loop or room template, and the settings of a room template. It is saved, not live, until publish_code.", "code:write", false, false,
                         object_schema({{"gameId", kGameId}, {"kind", kKind}, {"id", kCodeId}, {"source", {{"type", "string"}, {"description", "The whole Luau source"}}}, {"settings", kSettings}},
                                       {"gameId", "kind", "id", "source"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");
                             std::string id = text_arg(args, "id");

                             if (!kind || game.empty() || id.empty())
                             {
                                 return missing("gameId, kind or id");
                             }

                             return call(request, "POST", std::string(kind->base) + "/save", "", with_settings(args, {{"gameId", game}, {std::string(kind->id), id}, {"source", text_arg(args, "source")}}));
                         }});

        tools.push_back({"test_code", "Test server code",
                         "Run a Luau source of a plugin or a loop once on the server without making it live, and get what it returned, printed or failed with. "
                         "For a plugin name its handler, for a loop it runs start and one tick.",
                         "code:write", false, false,
                         object_schema({{"gameId", kGameId},
                                        {"kind", {{"type", "string"}, {"enum", {"plugin", "loop"}}}},
                                        {"id", kCodeId},
                                        {"source", {{"type", "string"}, {"description", "The Luau source to run"}}},
                                        {"handler", {{"type", "string"}, {"description", "Plugin only: the handler to call"}}},
                                        {"handlerKind", {{"type", "string"}, {"description", "Plugin only: rpc by default"}}},
                                        {"params", {{"type", "object"}, {"description", "Plugin only: what the handler gets"}}},
                                        {"playerId", {{"type", "string"}, {"description", "Plugin only: run as this player"}}}},
                                       {"gameId", "kind", "id", "source"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");
                             std::string id = text_arg(args, "id");

                             if (!kind || kind->name == "room" || game.empty() || id.empty())
                             {
                                 return missing("gameId, kind (plugin or loop) or id");
                             }

                             json body = {{"gameId", game}, {std::string(kind->id), id}, {"source", text_arg(args, "source")}};

                             if (kind->name == "plugin")
                             {
                                 body["name"] = text_arg(args, "handler");
                                 body["kind"] = text_arg(args, "handlerKind");
                                 body["playerId"] = text_arg(args, "playerId");

                                 if (auto params = args.find("params"); params != args.end() && params->is_object())
                                 {
                                     body["params"] = *params;
                                 }
                             }

                             return call(request, "POST", std::string(kind->base) + "/test", "", body);
                         }});

        tools.push_back({"publish_code", "Publish server code", "Put the saved version of a plugin, loop or room template live for every player. Ask the user first.", "code:publish", false, true,
                         object_schema({{"gameId", kGameId}, {"kind", kKind}, {"id", kCodeId}}, {"gameId", "kind", "id"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");
                             std::string id = text_arg(args, "id");

                             if (!kind || game.empty() || id.empty())
                             {
                                 return missing("gameId, kind or id");
                             }

                             return call(request, "POST", std::string(kind->base) + "/publish", "", {{"gameId", game}, {std::string(kind->id), id}});
                         }});

        tools.push_back({"delete_code", "Delete server code", "Delete a plugin, loop or room template with every version of it. It can't be undone, ask the user first.", "code:delete", false, true,
                         object_schema({{"gameId", kGameId}, {"kind", kKind}, {"id", kCodeId}}, {"gameId", "kind", "id"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");
                             std::string id = text_arg(args, "id");

                             if (!kind || game.empty() || id.empty())
                             {
                                 return missing("gameId, kind or id");
                             }

                             return call(request, "POST", std::string(kind->base) + "/delete", "", {{"gameId", game}, {std::string(kind->id), id}});
                         }});

        tools.push_back({"set_sign_in_methods", "Set sign in methods", "Turn email and password or guests on or off for a game. A guest starts without an account and can add an email later.",
                         "games:write", false, false,
                         object_schema({{"gameId", kGameId}, {"emailPassword", {{"type", "boolean"}}}, {"guest", {{"type", "boolean"}}}}, {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");
                             std::string text;

                             if (game.empty())
                             {
                                 return missing("gameId");
                             }

                             for (const auto &[field, method] : {std::pair{"emailPassword", "email_password"}, std::pair{"guest", "guest"}})
                             {
                                 auto value = args.find(field);

                                 if (value == args.end() || !value->is_boolean())
                                 {
                                     continue;
                                 }

                                 Result result = call(request, "POST", "/api/game/auth-method", "", {{"gameId", game}, {"method", method}, {"enabled", value->get<bool>()}});

                                 if (result.error)
                                 {
                                     return result;
                                 }

                                 text += std::string(field) + " is " + (value->get<bool>() ? "on" : "off") + ". ";
                             }

                             return text.empty() ? missing("emailPassword or guest") : Result{text};
                         }});

        tools.push_back({"list_api_routes", "List API routes", "The routes of the panel API that call_api can reach with the scopes the user gave, and the scope each one needs.", "", true, false,
                         object_schema(json::object(), {}),
                         [](const Request &, const Access &access, const json &)
                         {
                             json routes = json::array();

                             for (const auto &route : ansekai::oauth::token_routes())
                             {
                                 bool given = std::ranges::find(access.scopes, route.scope) != access.scopes.end();

                                 routes.push_back({{"method", route.method}, {"path", route.path}, {"scope", route.scope}, {"allowed", given}});
                             }

                             return clipped(written(json{{"note", "GET takes the game as id in the query, POST as gameId in the JSON body. Read search_docs for the fields of a route."}, {"routes", routes}}));
                         }});

        tools.push_back({"read_logs", "Read logs", "The newest lines that plugins, loops or rooms of a game printed, and the errors that stopped them.", "logs:read", true, false,
                         object_schema({{"gameId", kGameId}, {"kind", kKind}}, {"gameId", "kind"}),
                         [](const Request &, const Access &access, const json &args)
                         {
                             const Kind *kind = kind_of(args);
                             std::string game = text_arg(args, "gameId");

                             if (!kind || game.empty())
                             {
                                 return missing("gameId or kind");
                             }

                             if (!owns(access, game))
                             {
                                 return Result{"Not allowed: this assistant doesn't reach that game.", true};
                             }

                             return clipped(written(json{{"lines", ansekai::logs::recent(ansekai::db::thread_connection(), kind->name, game)}}));
                         }});

        tools.push_back({"list_players", "List players", "The players of a game, newest first, 50 a page.", "players:read", true, false,
                         object_schema({{"gameId", kGameId}, {"search", {{"type", "string"}, {"description", "A name, email or id to look for"}}}, {"page", {{"type", "integer"}, {"minimum", 1}}}}, {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");
                             auto page = args.find("page");
                             std::string query = "id=" + escaped(game) + "&search=" + escaped(text_arg(args, "search"));

                             if (page != args.end() && page->is_number_integer())
                             {
                                 query += "&page=" + std::to_string(page->get<int>());
                             }

                             return game.empty() ? missing("gameId") : call(request, "GET", "/api/game/players", query);
                         }});

        tools.push_back({"read_data", "Read game data", "The saved data of a game, or of one player of it.", "data:read", true, false,
                         object_schema({{"gameId", kGameId}, {"playerId", {{"type", "string"}, {"description", "Only this player"}}}}, {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");
                             std::string query = "id=" + escaped(game);

                             if (std::string player = text_arg(args, "playerId"); !player.empty())
                             {
                                 query += "&playerId=" + escaped(player);
                             }

                             return game.empty() ? missing("gameId") : call(request, "GET", "/api/game/data", query);
                         }});

        tools.push_back({"read_content", "Read content",
                         "The texts in every language and the remote config of a game: its draft, its languages and default language, its versions and which one is live.", "data:read", true, false,
                         object_schema({{"gameId", kGameId}}, {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");

                             return game.empty() ? missing("gameId") : call(request, "GET", "/api/game/content", "id=" + escaped(game));
                         }});

        tools.push_back({"save_content", "Save content",
                         "Change the draft of texts and remote config in one step, players see nothing until publish_content. texts is {key: {language: text}}, a language set to null deletes "
                         "only that text and a key set to null deletes the key. config is {key: {type, value}} with type bool, int, float, string or json, or {key: null}. "
                         "languages replaces the list, like [\"en\", \"tr\"], and defaultLanguage picks one of them. Keys use letters, digits, dots, dashes and underscores.",
                         "data:write", false, false,
                         object_schema({{"gameId", kGameId},
                                        {"texts", {{"type", "object"}, {"description", "{key: {language: text or null}} or {key: null}"}}},
                                        {"config", {{"type", "object"}, {"description", "{key: {type, value}} or {key: null}"}}},
                                        {"languages", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "Every language of the game, like en, tr or pt-BR"}}},
                                        {"defaultLanguage", {{"type", "string"}, {"description", "What a player in another language gets"}}}},
                                       {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");

                             if (game.empty())
                             {
                                 return missing("gameId");
                             }

                             json body = {{"gameId", game}};

                             for (const char *name : {"texts", "config", "languages", "defaultLanguage"})
                             {
                                 if (auto field = args.find(name); field != args.end())
                                 {
                                     body[name] = *field;
                                 }
                             }

                             return call(request, "POST", "/api/game/content/save", "", body);
                         }});

        tools.push_back({"publish_content", "Publish content",
                         "Put the draft of texts and remote config live, or make an older version live again with version. Every player gets it at the next start. Ask the user first.",
                         "data:write", false, true,
                         object_schema({{"gameId", kGameId}, {"version", {{"type", "integer"}, {"description", "Only to roll back: the version to make live again"}}}}, {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");
                             auto version = args.find("version");

                             if (game.empty())
                             {
                                 return missing("gameId");
                             }

                             if (version != args.end() && version->is_number_integer())
                             {
                                 return call(request, "POST", "/api/game/content/rollback", "", {{"gameId", game}, {"version", *version}});
                             }

                             return call(request, "POST", "/api/game/content/publish", "", {{"gameId", game}});
                         }});

        tools.push_back({"get_metrics", "Get metrics", "Players, requests, rooms and errors of a game over time.", "metrics:read", true, false,
                         object_schema({{"gameId", kGameId}, {"range", {{"type", "string"}, {"enum", {"1h", "24h", "7d", "30d", "90d"}}}}}, {"gameId"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string game = text_arg(args, "gameId");
                             std::string range = text_arg(args, "range");

                             return game.empty() ? missing("gameId") : call(request, "GET", "/api/game/metrics", "id=" + escaped(game) + "&range=" + escaped(range.empty() ? "24h" : range));
                         }});

        tools.push_back({"call_api", "Call the API",
                         "Call any other route of the Ansekai panel API under /api/game or /api/games, like module settings, realtime data, storage or rooms. list_api_routes tells which routes there are. "
                         "The game goes in the query as id for GET and in the body as gameId for POST. Routes outside the scopes the user allowed answer not allowed. "
                         "Prefer the other tools when one fits, and ask the user before a call that changes a live game.",
                         "", false, true,
                         object_schema({{"method", {{"type", "string"}, {"enum", {"GET", "POST"}}}},
                                        {"path", {{"type", "string"}, {"description", "Like /api/game/realtime"}}},
                                        {"query", {{"type", "object"}, {"additionalProperties", {{"type", "string"}}}, {"description", "Values of the query for GET"}}},
                                        {"body", {{"type", "object"}, {"description", "The JSON body for POST"}}}},
                                       {"method", "path"}),
                         [](const Request &request, const Access &, const json &args)
                         {
                             std::string method = text_arg(args, "method");
                             std::string path = text_arg(args, "path");

                             if ((method != "GET" && method != "POST") || !(path == "/api/games" || path == "/api/game" || path.starts_with("/api/game/")))
                             {
                                 return missing("method or path, it must be a route under /api/game or /api/games");
                             }

                             std::string query;

                             if (auto values = args.find("query"); values != args.end() && values->is_object())
                             {
                                 for (const auto &[name, value] : values->items())
                                 {
                                     query += (query.empty() ? "" : "&") + escaped(name) + "=" + escaped(value.is_string() ? value.get<std::string>() : value.dump());
                                 }
                             }

                             auto body = args.find("body");

                             return call(request, method, path, query, method == "POST" && body != args.end() && body->is_object() ? *body : json(nullptr));
                         }});

        return tools;
    }

    const std::vector<Tool> &tools()
    {
        static const std::vector<Tool> list = make_tools();

        return list;
    }

    bool allowed(const Tool &tool, const Access &access)
    {
        return tool.scope.empty() || std::ranges::find(access.scopes, tool.scope) != access.scopes.end();
    }

    Response answer(int status, const json &body)
    {
        return {.status = status, .body = written(body, -1), .headers = {{"Access-Control-Allow-Origin", "*"}, {"Cache-Control", "no-store"}}};
    }

    bool known_id(const json &id)
    {
        return id.is_string() || id.is_number() || id.is_null();
    }

    json rpc_error(const json &id, int code, std::string_view message)
    {
        return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
    }

    json rpc_result(const json &id, json result)
    {
        return {{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}};
    }

    // No token, or one that ended: the assistant finds the authorization server from here and asks the user (RFC 9728)
    Response unauthorized(const Request &request)
    {
        std::string challenge = "Bearer resource_metadata=\"" + ansekai::oauth::issuer() + "/.well-known/oauth-protected-resource/mcp\"";

        if (!request.header("Authorization").empty())
        {
            challenge += ", error=\"invalid_token\"";
        }

        return {.status = 401,
                .body = json{{"error", "unauthorized"}}.dump(),
                .headers = {{"WWW-Authenticate", challenge}, {"Access-Control-Allow-Origin", "*"}, {"Access-Control-Expose-Headers", "WWW-Authenticate"}}};
    }

    json tool_json(const Tool &tool)
    {
        return {{"name", tool.name},
                {"title", tool.title},
                {"description", tool.description},
                {"inputSchema", tool.schema},
                {"annotations", {{"title", tool.title}, {"readOnlyHint", tool.read_only}, {"destructiveHint", tool.destructive}, {"openWorldHint", false}}}};
    }

    Response handle(const Request &request)
    {
        auto access = ansekai::oauth::bearer_access(request);

        if (!access)
        {
            return unauthorized(request);
        }

        json message = ansekai::core::parse_json(request.body);

        if (message.is_discarded())
        {
            return answer(400, rpc_error(nullptr, -32700, "Parse error"));
        }

        if (!message.is_object() || text_arg(message, "jsonrpc") != "2.0" || !message.contains("method") || !message["method"].is_string())
        {
            return answer(400, rpc_error(message.is_object() && message.contains("id") && known_id(message["id"]) ? message["id"] : json(nullptr), -32600, "Invalid request"));
        }

        // A notification or an answer of the client needs nothing back
        if (!message.contains("id"))
        {
            return {.status = 202, .body = "", .headers = {{"Access-Control-Allow-Origin", "*"}}};
        }

        const json &id = message["id"];

        // It comes back as it is, so only what JSON-RPC names an id is one
        if (!known_id(id))
        {
            return answer(400, rpc_error(nullptr, -32600, "Invalid request"));
        }

        std::string method = message["method"];
        json params = message.contains("params") && message["params"].is_object() ? message["params"] : json::object();

        if (method == "initialize")
        {
            std::string asked = text_arg(params, "protocolVersion");
            std::string version = std::ranges::find(kProtocols, asked) != kProtocols.end() ? asked : std::string(kProtocols.front());

            return answer(200, rpc_result(id, {{"protocolVersion", version},
                                               {"capabilities", {{"tools", {{"listChanged", false}}}}},
                                               {"serverInfo", {{"name", "ansekai"}, {"title", "Ansekai"}, {"version", ANSEKAI_VERSION}}},
                                               {"instructions", kInstructions}}));
        }

        if (method == "ping")
        {
            return answer(200, rpc_result(id, json::object()));
        }

        // Only the tools of the scopes the user allowed, the assistant never sees one it can't use
        if (method == "tools/list")
        {
            json list = json::array();

            for (const Tool &tool : tools())
            {
                if (allowed(tool, *access))
                {
                    list.push_back(tool_json(tool));
                }
            }

            return answer(200, rpc_result(id, {{"tools", list}}));
        }

        if (method == "tools/call")
        {
            std::string name = text_arg(params, "name");
            json args = params.contains("arguments") && params["arguments"].is_object() ? params["arguments"] : json::object();
            auto tool = std::ranges::find_if(tools(), [&name](const Tool &item) { return item.name == name; });

            if (tool == tools().end() || !allowed(*tool, *access))
            {
                return answer(200, rpc_error(id, -32602, "Unknown tool: " + name));
            }

            Result result = tool->run(request, *access, args);

            return answer(200, rpc_result(id, {{"content", {{{"type", "text"}, {"text", result.text}}}}, {"isError", result.error}}));
        }

        return answer(200, rpc_error(id, -32601, "Method not found: " + method));
    }

    Response preflight(const Request &)
    {
        return {.status = 204,
                .body = "",
                .headers = {{"Access-Control-Allow-Origin", "*"},
                            {"Access-Control-Allow-Methods", "POST, OPTIONS"},
                            {"Access-Control-Allow-Headers", "Content-Type, Authorization, Mcp-Protocol-Version, Mcp-Session-Id"},
                            {"Access-Control-Expose-Headers", "WWW-Authenticate"},
                            {"Access-Control-Max-Age", "86400"}}};
    }

    // There is no stream to open, every answer comes with its request
    Response no_stream(const Request &)
    {
        return {.status = 405, .body = json{{"error", "method_not_allowed"}}.dump(), .headers = {{"Allow", "POST, OPTIONS"}, {"Access-Control-Allow-Origin", "*"}}};
    }
} // namespace

/**
 * Add the routes of /mcp
 */
void ansekai::mcp::add_routes(Router &routes)
{
    router = &routes;

    routes.add("POST", "/mcp", [](const Request &request) { return handle(request); }, RouteMode::Blocking);
    routes.add("OPTIONS", "/mcp", [](const Request &request) { return preflight(request); });
    routes.add("GET", "/mcp", [](const Request &request) { return no_stream(request); });
    routes.add("DELETE", "/mcp", [](const Request &request) { return no_stream(request); });
}
