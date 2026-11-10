#include "anteiku/network/homes.hpp"

#include "anteiku/auth/routes.hpp"
#include "anteiku/loops/loops.hpp"
#include "anteiku/network/gossip.hpp"
#include "anteiku/network/network.hpp"
#include "anteiku/players/routes.hpp"
#include "anteiku/site/site.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <cctype>
#include <charconv>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using anteiku::network::homes::Placement;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kTicketHeader = "X-Anteiku-Ticket";
constexpr std::string_view kTicketPrefix = "t1.";
constexpr std::chrono::seconds kForwardTicket(60);
constexpr std::chrono::minutes kPanelTicket(15); // The file browser of the panel talks to the home itself for this long
constexpr long kTimeoutSeconds = 15;

namespace
{
    std::mutex keys_mutex;
    std::map<std::string, std::string, std::less<>> remote_keys; // Key of a game on another member, the name of that member

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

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

    std::string sign(std::string_view text)
    {
        auto settings = anteiku::site::settings();
        std::string signed_part = settings->network_id + ":" + std::string(text);
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned int size = 0;
        static constexpr char kHex[] = "0123456789abcdef";

        HMAC(EVP_sha256(), settings->gossip_key.data(), static_cast<int>(settings->gossip_key.size()),
             reinterpret_cast<const unsigned char *>(signed_part.data()), signed_part.size(), out, &size);

        std::string hex;

        for (unsigned int index = 0; index < size; index++)
        {
            hex += kHex[out[index] >> 4];
            hex += kHex[out[index] & 15];
        }

        return hex;
    }

    struct Answer
    {
        long status = 0; // 0 means that nothing answered
        std::string content_type;
        std::string body;
    };

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);

        return size * count;
    }

    Answer call(std::string_view method, const std::string &url, std::string_view body, std::string_view content_type, const std::string &ticket)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        curl_slist *list = curl_slist_append(nullptr, ("X-Anteiku-Ticket: " + ticket).c_str());

        if (!content_type.empty())
        {
            list = curl_slist_append(list, ("Content-Type: " + std::string(content_type)).c_str());
        }

        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);
        std::string method_text(method);
        Answer answer;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_CUSTOMREQUEST, method_text.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &answer.body);

        if (method != "GET")
        {
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, body.data());
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        }

        if (curl_easy_perform(curl.get()) != CURLE_OK)
        {
            return {};
        }

        char *type = nullptr;

        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &answer.status);
        curl_easy_getinfo(curl.get(), CURLINFO_CONTENT_TYPE, &type);
        answer.content_type = type != nullptr ? type : "application/json";

        return answer;
    }

    Response node_down(const std::string &home)
    {
        return {.status = 503, .body = json{{"error", "node_down"}, {"node", home}}.dump()};
    }

    // The account as a node keeps it, without its password, nobody signs in on a node
    json user_json(Database &database, const std::string &user_id)
    {
        auto rows = database.query("SELECT id, email, display_name, username, plan FROM users WHERE id = $1", {user_id});

        if (rows.empty())
        {
            return nullptr;
        }

        const auto &row = rows.front();
        auto text = [](const anteiku::db::Value &value) { return value ? json(*value) : json(nullptr); };

        return {{"id", *row[0]}, {"email", text(row[1])}, {"displayName", *row[2]}, {"username", text(row[3])}, {"plan", *row[4]}};
    }

    void store_user(Database &database, const json &user)
    {
        auto text = [&user](const char *name) { return user.contains(name) && user[name].is_string() ? anteiku::db::Value(user[name].get<std::string>()) : std::nullopt; };

        database.query("INSERT INTO users (id, email, display_name, username, plan) VALUES ($1, $2, $3, $4, $5) "
                       "ON CONFLICT (id) DO UPDATE SET email = $2, display_name = $3, username = $4, plan = $5",
                       {text("id"), text("email"), text("displayName"), text("username"), text("plan")});
    }

    // Members call these on a node, only with a ticket of the network
    Response node_create(const Request &request)
    {
        auto settings = anteiku::site::settings();
        auto user = anteiku::network::homes::ticket_user(request);
        json body = json::parse(request.body, nullptr, false);

        if (settings->role != "node" || !user)
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || !body.contains("game") || !body["game"].is_object() || !body.contains("owner") || !body["owner"].is_object() ||
            text_field(body["owner"], "id") != *user)
        {
            return error_response(400, "invalid_request");
        }

        const json &game = body["game"];
        auto &database = anteiku::db::thread_connection();
        anteiku::db::Transaction transaction(database);

        store_user(database, body["owner"]);

        // A retry after a lost answer finds the game already here
        database.query("INSERT INTO games (id, owner_id, name, genre, created_at, api_key, home, region) VALUES ($1, $2, $3, $4, $5::timestamptz, $6, $7, $8) "
                       "ON CONFLICT (id) DO NOTHING",
                       {text_field(game, "id"), *user, text_field(game, "name"), text_field(game, "genre"), text_field(game, "createdAt"),
                        text_field(game, "apiKey"), settings->node_name, text_field(game, "region")});
        transaction.commit();

        return {.status = 201, .body = "{}"};
    }

    Response node_user(const Request &request)
    {
        auto user = anteiku::network::homes::ticket_user(request);
        json body = json::parse(request.body, nullptr, false);

        if (anteiku::site::settings()->role != "node" || !user)
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || text_field(body, "id") != *user)
        {
            return error_response(400, "invalid_request");
        }

        store_user(anteiku::db::thread_connection(), body);
        anteiku::loops::apply_plan(*user);

        return {.body = "{}"};
    }

    // Every region with its servers, the panel offers them when a game is created
    Response regions(const Request &request)
    {
        if (!anteiku::auth::request_user(request))
        {
            return error_response(401, "not_signed_in");
        }

        auto settings = anteiku::site::settings();
        auto health = anteiku::network::gossip::health();
        std::map<std::string, std::pair<int, int>> counts; // Servers, healthy ones

        for (const auto &row : anteiku::db::thread_connection().query("SELECT name, region FROM network_members WHERE region <> ''"))
        {
            auto found = health.find(*row[0]);
            bool healthy = *row[0] == settings->node_name || (found != health.end() && found->second.status == "alive");

            counts[*row[1]].first++;
            counts[*row[1]].second += healthy ? 1 : 0;
        }

        json list = json::array();

        for (const auto &[name, count] : counts)
        {
            list.push_back({{"name", name}, {"servers", count.first}, {"healthy", count.second}});
        }

        return {.body = json{{"regions", list}, {"default", settings->region}}.dump()};
    }

    // The file browser of the panel moves files with the home itself, the main can't carry a stream
    Response panel_ticket(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);
        auto user = anteiku::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string game = body.is_object() ? text_field(body, "gameId") : "";
        auto rows = is_uuid(game) ? anteiku::db::thread_connection().query("SELECT home FROM games WHERE id = $1 AND owner_id = $2", {game, user->id})
                                  : anteiku::db::Rows{};

        if (rows.empty())
        {
            return error_response(404, "game_not_found");
        }

        const std::string &home = *rows.front()[0];

        if (home.empty() || home == anteiku::site::settings()->node_name)
        {
            return {.body = json{{"url", ""}, {"ticket", ""}}.dump()};
        }

        if (anteiku::network::homes::down(home))
        {
            return node_down(home);
        }

        return {.body = json{{"url", anteiku::network::url_of(home)}, {"ticket", anteiku::network::homes::ticket(user->id, kPanelTicket)}}.dump()};
    }

    // Any member answers where a game lives, the SDK asks here once and remembers it
    Response home_of(const Request &request)
    {
        std::string key(request.header("X-Anteiku-Key"));

        if (key.empty())
        {
            key = request.query_value("key");
        }

        auto rows = key.empty() ? anteiku::db::Rows{} : anteiku::db::thread_connection().query("SELECT home, region FROM games WHERE api_key = $1", {key});

        if (rows.empty())
        {
            return error_response(404, "game_not_found");
        }

        auto settings = anteiku::site::settings();
        const std::string &home = *rows.front()[0];

        // Empty tells the SDK to stay where it asked, the main serves its own games under the address of the site
        std::string url = home.empty() || (home == settings->node_name && settings->role == "main") ? "" : anteiku::network::url_of(home);

        return {.body = json{{"home", url}, {"region", *rows.front()[1]}}.dump()};
    }
} // namespace

/**
 * A ticket for a user
 */
std::string anteiku::network::homes::ticket(const std::string &user_id, std::chrono::seconds life)
{
    std::string text = user_id + "." + std::to_string(now_seconds() + life.count());

    return std::string(kTicketPrefix) + text + "." + sign(text);
}

/**
 * The user of a valid ticket
 */
std::optional<std::string> anteiku::network::homes::ticket_user(const Request &request)
{
    std::string ticket(request.header(kTicketHeader));

    if (ticket.empty())
    {
        ticket = request.query_value("ticket");
    }

    if (!ticket.starts_with(kTicketPrefix) || anteiku::site::settings()->gossip_key.empty())
    {
        return std::nullopt;
    }

    std::string_view rest = std::string_view(ticket).substr(kTicketPrefix.size());
    std::size_t first = rest.find('.');
    std::size_t second = first == std::string_view::npos ? first : rest.find('.', first + 1);

    if (second == std::string_view::npos)
    {
        return std::nullopt;
    }

    std::string_view user = rest.substr(0, first);
    std::string_view expires = rest.substr(first + 1, second - first - 1);
    std::string expected = sign(rest.substr(0, second));
    std::string_view signature = rest.substr(second + 1);
    int64_t until = 0;

    if (!is_uuid(user) || std::from_chars(expires.data(), expires.data() + expires.size(), until).ec != std::errc{} || until < now_seconds() ||
        signature.size() != expected.size() || CRYPTO_memcmp(signature.data(), expected.data(), expected.size()) != 0)
    {
        return std::nullopt;
    }

    return std::string(user);
}

/**
 * Send a request of the panel to the home of its game
 */
std::optional<Response> anteiku::network::homes::forward(const Request &request)
{
    auto settings = anteiku::site::settings();

    if (settings->role != "main" || (request.path != "/api/game" && !request.path.starts_with("/api/game/")) || request.path == "/api/game/ticket")
    {
        return std::nullopt;
    }

    // Reading pages put the game in the query, changes put it in the body
    std::string game = request.query_value("id");

    if (game.empty())
    {
        json body = json::parse(request.body, nullptr, false);

        game = body.is_object() ? text_field(body, "gameId") : "";
    }

    auto user = is_uuid(game) ? anteiku::auth::request_user(request) : std::nullopt;

    if (!user)
    {
        return std::nullopt;
    }

    auto rows = anteiku::db::thread_connection().query("SELECT home FROM games WHERE id = $1 AND owner_id = $2", {game, user->id});

    if (rows.empty() || rows.front()[0]->empty() || *rows.front()[0] == settings->node_name)
    {
        return std::nullopt;
    }

    const std::string &home = *rows.front()[0];

    if (down(home))
    {
        return node_down(home);
    }

    std::string url = anteiku::network::url_of(home) + std::string(request.path) + (request.query.empty() ? "" : "?" + std::string(request.query));
    Answer answer = call(request.method, url, request.body, request.header("Content-Type"), ticket(user->id, kForwardTicket));

    if (answer.status == 0)
    {
        return node_down(home);
    }

    return Response{.status = static_cast<int>(answer.status), .content_type = answer.content_type, .body = std::move(answer.body)};
}

/**
 * A game client on the wrong server
 */
std::optional<Response> anteiku::network::homes::misdirected(const Request &request)
{
    if (anteiku::site::settings()->role != "main" || request.path.starts_with("/api/network/"))
    {
        return std::nullopt;
    }

    std::string key(request.header("X-Anteiku-Key"));

    if (key.empty() && request.path.starts_with("/api/"))
    {
        key = request.query_value("key");
    }

    if (key.empty())
    {
        return std::nullopt;
    }

    std::scoped_lock lock(keys_mutex);
    auto found = remote_keys.find(key);

    if (found == remote_keys.end())
    {
        return std::nullopt;
    }

    // A link to a file can be made before the SDK knows the home, an image tag follows a redirect
    if (request.method == "GET" && request.path == "/api/storage/file")
    {
        return anteiku::http::redirect_response(anteiku::network::url_of(found->second) + std::string(request.path) + "?" + std::string(request.query));
    }

    // 421 is the code of a request that reached a server that doesn't serve it
    return anteiku::players::client_cors({.status = 421, .body = json{{"error", "wrong_home"}, {"home", anteiku::network::url_of(found->second)}}.dump()});
}

/**
 * Remember the keys of games on other members
 */
void anteiku::network::homes::load(Database &database)
{
    auto rows = database.query("SELECT api_key, home FROM games WHERE home <> '' AND home <> (SELECT node_name FROM site_settings)");
    std::scoped_lock lock(keys_mutex);

    remote_keys.clear();

    for (const auto &row : rows)
    {
        remote_keys.emplace(*row[0], *row[1]);
    }
}

/**
 * Pick the member of a region for a new game
 */
std::expected<Placement, Response> anteiku::network::homes::place(Database &database, const std::string &region)
{
    auto settings = anteiku::site::settings();

    // A server that isn't in a network yet keeps every game, they get its region when it makes one
    if (settings->network_id.empty())
    {
        return Placement{settings->node_name, settings->region};
    }

    std::string wanted = region.empty() ? settings->region : anteiku::network::clean_region(region);

    if (wanted.empty())
    {
        return std::unexpected(error_response(400, "invalid_region"));
    }

    auto rows = database.query("SELECT m.name, (SELECT count(*) FROM games g WHERE g.home = m.name) AS games FROM network_members m "
                               "WHERE m.region = $1 ORDER BY games, m.joined_at, m.name",
                               {wanted});

    if (rows.empty())
    {
        return std::unexpected(error_response(400, "unknown_region"));
    }

    for (const auto &row : rows)
    {
        if (*row[0] == settings->node_name || !down(*row[0]))
        {
            return Placement{*row[0], wanted};
        }
    }

    return std::unexpected(error_response(503, "region_down"));
}

/**
 * Make a game on its home
 */
std::optional<Response> anteiku::network::homes::create_remote(Database &database, const std::string &home, const std::string &game_id)
{
    auto rows = database.query("SELECT id, name, genre, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), api_key, region, owner_id "
                               "FROM games WHERE id = $1",
                               {game_id});
    const auto &row = rows.front();
    json body = {{"game", {{"id", *row[0]}, {"name", *row[1]}, {"genre", *row[2]}, {"createdAt", *row[3]}, {"apiKey", *row[4]}, {"region", *row[5]}}},
                 {"owner", user_json(database, *row[6])}};
    Answer answer = call("POST", anteiku::network::url_of(home) + "/api/network/games", body.dump(), "application/json", ticket(*row[6], kForwardTicket));

    if (answer.status != 201)
    {
        std::cerr << "creating game " << game_id << " on " << home << " failed, status " << answer.status << std::endl;
        return node_down(home);
    }

    std::scoped_lock lock(keys_mutex);

    remote_keys.emplace(*row[4], home);

    return std::nullopt;
}

/**
 * Tell the members with games of an account about it
 */
void anteiku::network::homes::push_user(Database &database, const std::string &user_id)
{
    json user = user_json(database, user_id);

    for (const auto &row : database.query("SELECT DISTINCT home FROM games WHERE owner_id = $1 AND home <> '' AND home <> (SELECT node_name FROM site_settings)", {user_id}))
    {
        if (!down(*row[0]))
        {
            call("POST", anteiku::network::url_of(*row[0]) + "/api/network/users", user.dump(), "application/json", ticket(user_id, kForwardTicket));
        }
    }
}

/**
 * Is the home of a game down
 */
bool anteiku::network::homes::down(const std::string &home)
{
    auto health = anteiku::network::gossip::health();
    auto found = health.find(home);

    return found != health.end() && found->second.status == "dead";
}

/**
 * Add the routes
 */
void anteiku::network::homes::add_routes(Router &router)
{
    router.add("GET", "/api/regions", [](const Request &request) { return regions(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/ticket", [](const Request &request) { return panel_ticket(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/games", [](const Request &request) { return node_create(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/users", [](const Request &request) { return node_user(request); }, RouteMode::Blocking);
    anteiku::players::add_client_route(router, "GET", "/api/network/home", [](const Request &request) { return home_of(request); });
}
