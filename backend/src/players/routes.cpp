#include "anteiku/players/routes.hpp"

#include "anteiku/auth/accounts.hpp"
#include "anteiku/auth/routes.hpp"
#include "anteiku/cache/routes.hpp"
#include "anteiku/data/routes.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/games/modules.hpp"
#include "anteiku/limits/limits.hpp"
#include "anteiku/link/cipher.hpp"
#include "anteiku/link/kem.hpp"
#include "anteiku/players/players.hpp"
#include "anteiku/players/stopped.hpp"
#include "anteiku/plugins/routes.hpp"
#include "anteiku/realtime/routes.hpp"
#include "anteiku/rooms/rooms.hpp"
#include "anteiku/storage/routes.hpp"
#include "anteiku/usage/cpu.hpp"
#include "anteiku/webtransport/server.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <exception>
#include <format>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <utility>

/**
 * Usings
 */
using anteiku::core::Config;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using anteiku::link::SessionTable;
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
    std::string to_hex(std::string_view bytes)
    {
        std::string text;

        for (unsigned char byte : bytes)
        {
            text += std::format("{:02x}", byte);
        }

        return text;
    }

    // Empty means that the text is not hex
    std::optional<std::string> from_hex(std::string_view text)
    {
        if (text.size() % 2 != 0)
        {
            return std::nullopt;
        }

        std::string bytes;

        for (std::size_t index = 0; index < text.size(); index += 2)
        {
            unsigned value = 0;
            auto end = text.data() + index + 2;
            auto result = std::from_chars(text.data() + index, end, value, 16);

            if (result.ec != std::errc() || result.ptr != end)
            {
                return std::nullopt;
            }

            bytes.push_back(static_cast<char>(value));
        }

        return bytes;
    }

    // Turn a key exchange setting into the name of its algorithm
    std::string algorithm_of(std::string_view key_exchange)
    {
        return key_exchange == "ml_kem_512" ? "ML-KEM-512" : key_exchange == "ml_kem_768" ? "ML-KEM-768" : "ML-KEM-1024";
    }

    json player_json(const Player &player)
    {
        return {{"id", player.id}, {"email", player.guest ? json(nullptr) : json(player.email)}, {"guest", player.guest}};
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<GameAccess> access_of(const Request &request, const std::string &module = "auth")
    {
        std::string_view key = request.header("X-Anteiku-Key");

        return key.empty() ? std::nullopt : anteiku::players::find_access(anteiku::db::thread_connection(), key, module);
    }

    // A connection for one plugin only opens while that plugin keeps its own settings, otherwise the module decides
    std::optional<GameAccess> own_road(std::optional<GameAccess> access, const std::string &module)
    {
        if (access && anteiku::games::plugin_key(module) && !anteiku::games::module_in_game(anteiku::db::thread_connection(), access->game_id, module))
        {
            return anteiku::players::find_access_by_id(anteiku::db::thread_connection(), access->game_id, "plugins");
        }

        return access;
    }

    // Get the token after Bearer, it is empty if the header has another form
    std::string_view bearer_token(const Request &request)
    {
        std::string_view header = request.header("Authorization");

        return header.starts_with(kBearer) ? header.substr(kBearer.size()) : std::string_view();
    }

    Response signed_in(const Player &player, int status)
    {
        auto session = anteiku::players::create_session(anteiku::db::thread_connection(), player);

        return {.status = status, .body = json{{"player", player_json(player)}, {"token", session.token}, {"expiresAt", session.expires_at ? json(*session.expires_at) : json(nullptr)}}.dump()};
    }

    Response register_player(const GameAccess &access, const json &body)
    {
        if (!access.email_password)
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

        auto player = anteiku::players::create_player(anteiku::db::thread_connection(), access.game_id, email, password);

        if (!player)
        {
            return error_response(409, "email_taken");
        }

        anteiku::plugins::fire(access.game_id, "player.registered", player->id);

        return signed_in(*player, 201);
    }

    Response login(const GameAccess &access, const json &body)
    {
        if (!access.email_password)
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

        auto player = anteiku::players::verify_player(anteiku::db::thread_connection(), access.game_id, email, password);

        if (!player)
        {
            return error_response(401, "invalid_credentials");
        }

        anteiku::plugins::fire(access.game_id, "player.signed_in", player->id);

        return signed_in(*player, 200);
    }

    // A player without an account, the client keeps the token and comes back with it
    Response guest(const GameAccess &access, const json &)
    {
        if (!access.guest)
        {
            return error_response(403, "method_disabled");
        }

        Player player = anteiku::players::create_guest(anteiku::db::thread_connection(), access.game_id);

        anteiku::plugins::fire(access.game_id, "player.registered", player.id);

        return signed_in(player, 201);
    }

    // A guest adds an email and a password and keeps its id, its saves and its files
    Response upgrade(const GameAccess &access, const json &body, std::string_view token)
    {
        if (!access.email_password)
        {
            return error_response(403, "method_disabled");
        }

        Player player;

        switch (anteiku::players::session_player(anteiku::db::thread_connection(), access.game_id, token, player))
        {
        case anteiku::players::SessionState::Missing:
            return error_response(401, "not_signed_in");
        case anteiku::players::SessionState::Expired:
            return error_response(401, "token_expired");
        case anteiku::players::SessionState::Active:
            break;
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

        switch (anteiku::players::upgrade_guest(anteiku::db::thread_connection(), access.game_id, player.id, email, password, player))
        {
        case anteiku::players::Upgrade::EmailTaken:
            return error_response(409, "email_taken");
        case anteiku::players::Upgrade::NotGuest:
            return error_response(409, "not_a_guest");
        case anteiku::players::Upgrade::Done:
            break;
        }

        // The session that it has goes on, nothing to sign in again
        return {.body = json{{"player", player_json(player)}}.dump()};
    }

    Response me(const GameAccess &access, std::string_view token)
    {
        Player player;

        switch (anteiku::players::session_player(anteiku::db::thread_connection(), access.game_id, token, player))
        {
        case anteiku::players::SessionState::Missing:
            return error_response(401, "not_signed_in");
        case anteiku::players::SessionState::Expired:
            return error_response(401, "token_expired");
        case anteiku::players::SessionState::Active:
            break;
        }

        return {.body = json{{"player", player_json(player)}}.dump()};
    }

    Response logout(const GameAccess &access, std::string_view token)
    {
        anteiku::players::delete_session(anteiku::db::thread_connection(), access.game_id, token);

        return {.body = "{}"};
    }

    // Browser games run on other addresses, and a game key is public so any page can use these routes
    Response with_cors(Response response)
    {
        response.headers.emplace_back("Access-Control-Allow-Origin", "*");
        response.headers.emplace_back("Access-Control-Expose-Headers", "Retry-After, X-Anteiku-Protocol, X-Anteiku-Browser, X-Anteiku-Lane, ETag, Content-Range, Content-Disposition, Accept-Ranges");

        return response;
    }

    Response preflight(const Request &)
    {
        return with_cors({.status = 204,
                          .headers = {{"Access-Control-Allow-Methods", "GET, POST, OPTIONS"},
                                      {"Access-Control-Allow-Headers", "Content-Type, Authorization, X-Anteiku-Key, Range, If-None-Match"},
                                      {"Access-Control-Max-Age", "86400"}}});
    }

    // A browser can't open TCP or UDP, a module on them names what it takes instead
    bool over_link(const GameAccess &access)
    {
        return access.mode == "tcp" || access.mode == "udp";
    }

    std::string browser_list(const GameAccess &access)
    {
        std::string list;

        for (const std::string &mode : access.browser_modes)
        {
            list += (list.empty() ? "" : ",") + mode;
        }

        return list;
    }

    // Every connection reaches every module, a client on another one hears where the module wants it
    Response with_protocol(Response response, const GameAccess &access)
    {
        if (access.mode != "http")
        {
            response.headers.emplace_back("X-Anteiku-Protocol", access.mode);
        }

        if (over_link(access))
        {
            response.headers.emplace_back("X-Anteiku-Browser", browser_list(access));
        }

        return response;
    }

    // Asked before anything costly, a flood must not reach the password hash
    // The Web SDK starts every client on HTTP, so a game that ships it can't close HTTP, and browsers keep what they take for TCP or UDP
    bool wrong_connection(const GameAccess &access, std::string_view transport)
    {
        return access.exclusive && !transport.empty() && transport != access.mode && !(transport == "http" && access.web_sdk) &&
               !(over_link(access) && std::ranges::contains(access.browser_modes, transport));
    }

    Response refused(const GameAccess &access, std::string_view ip, std::string_view transport)
    {
        static anteiku::limits::Limiter limiter;

        // Deleted, or its account is held by the admin
        if (access.stopped)
        {
            return error_response(403, "game_stopped");
        }

        if (!access.sdk_access)
        {
            return error_response(403, "sdk_disabled");
        }

        // Says where the module is, so a client can move there instead of giving up
        if (wrong_connection(access, transport))
        {
            Response response = error_response(403, "wrong_connection");

            json body = {{"error", "wrong_connection"}, {"protocol", access.mode}};

            if (over_link(access))
            {
                body["browser"] = access.browser_modes;
            }

            response.body = body.dump();

            return response;
        }

        auto policy = anteiku::limits::parse_policy(json::parse(access.limits));
        auto verdict = limiter.check(access.game_id + "|" + access.module, policy.value_or(anteiku::limits::Policy{}), ip);

        if (verdict.status == 0)
        {
            return {.status = 0};
        }

        Response response = error_response(verdict.status, verdict.code);

        if (verdict.retry_after > 0)
        {
            response.body = json{{"error", verdict.code}, {"retryAfter", verdict.retry_after}}.dump();
            response.headers.emplace_back("Retry-After", std::to_string(verdict.retry_after));
        }

        return response;
    }

    // Every transport ends here, so all of them follow the same rules
    Response http_call(const Request &request, const std::function<Response(const GameAccess &, const json &)> &run)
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

        if (Response stop = refused(*access, request.peer, "http"); stop.status != 0)
        {
            return with_protocol(std::move(stop), *access);
        }

        return with_protocol(run(*access, body), *access);
    }

    Response http_token_call(const Request &request, const std::function<Response(const GameAccess &, std::string_view)> &run)
    {
        auto access = access_of(request);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = refused(*access, request.peer, "http"); stop.status != 0)
        {
            return with_protocol(std::move(stop), *access);
        }

        return with_protocol(run(*access, bearer_token(request)), *access);
    }

    // Keys of the TCP and UDP ports travel inside TLS, nothing else on this server hands out secrets
    Response open_link(const Config &config, SessionTable &sessions, const Request &request)
    {
        json wanted = json::parse(request.body, nullptr, false);
        std::string module = wanted.is_object() ? wanted.value("module", "auth") : "auth";

        if (!anteiku::games::known_module(module) && !anteiku::games::plugin_key(module))
        {
            return error_response(400, "invalid_module");
        }

        auto access = own_road(access_of(request, module), module);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = refused(*access, request.peer, ""); stop.status != 0)
        {
            return stop;
        }

        return anteiku::players::link_session(config, sessions, request, *access, access->game_id);
    }
} // namespace

/**
 * Hand out a key for TCP or UDP, the session belongs to the game or to a room of it
 */
Response anteiku::players::link_session(const Config &config, SessionTable &sessions, const Request &request, const GameAccess &access, const std::string &session_game)
{
    if (!request.secure && !config.insecure_link)
    {
        return error_response(403, "tls_required");
    }

    std::optional<anteiku::link::Encapsulation> encapsulation;

    if (access.key_exchange != "tls")
    {
        json body = json::parse(request.body, nullptr, false);
        auto public_key = body.is_object() ? from_hex(text_field(body, "publicKey")) : std::nullopt;

        if (public_key)
        {
            encapsulation = anteiku::link::encapsulate(algorithm_of(access.key_exchange), *public_key);
        }

        // The answer names the key exchange, a client learns which public key to send without trying them all
        if (!encapsulation)
        {
            return {.status = 400, .body = json{{"error", "invalid_public_key"}, {"keyExchange", access.key_exchange}}.dump()};
        }
    }

    auto session = sessions.create(session_game, anteiku::link::cipher_from(access.encryption), access.delivery == "reliable");

    if (!session)
    {
        return error_response(503, "busy");
    }

    json answer = {{"sessionId", to_hex(session->id)},
                   {"key", to_hex(session->key)},
                   {"encryption", access.encryption},
                   {"keyExchange", access.key_exchange},
                   {"mode", access.mode},
                   {"tcpPort", config.tcp_port},
                   {"udpPort", config.udp_port}};

    if (encapsulation)
    {
        answer["ciphertext"] = to_hex(encapsulation->ciphertext);

        // Nothing can use the session yet, its id only leaves with this answer
        session->key = anteiku::link::derive_key(encapsulation->secret, session->key);
    }

    return {.status = 201, .body = answer.dump()};
}

/**
 * Add a route for game clients
 */
void anteiku::players::add_client_route(Router &router, const char *method, const char *path, anteiku::http::Handler handler)
{
    // The game is learned from the key of the request, the time until then counts for it too
    router.add(method, path, [handler = std::move(handler)](const Request &request)
    {
        anteiku::usage::cpu::Scope cpu;

        return with_cors(handler(request));
    }, RouteMode::Blocking);
    router.add("OPTIONS", path, preflight);
}

/**
 * Add the headers that let browser games on other addresses read a response
 */
Response anteiku::players::client_cors(Response response)
{
    return with_cors(std::move(response));
}

/**
 * Answer the preflight of a route for game clients
 */
void anteiku::players::add_client_preflight(Router &router, const char *path)
{
    router.add("OPTIONS", path, preflight);
}

/**
 * Get what the key of a request says about a module of its game
 */
std::optional<GameAccess> anteiku::players::request_access(const Request &request, const std::string &module)
{
    return access_of(request, module);
}

/**
 * Get the token of a request
 */
std::string_view anteiku::players::request_token(const Request &request)
{
    return bearer_token(request);
}

/**
 * Ask if a client can reach a module
 */
Response anteiku::players::check_gate(const GameAccess &access, std::string_view ip, std::string_view transport)
{
    return refused(access, ip, transport);
}

/**
 * Tell a client on another connection where the module wants it
 */
Response anteiku::players::name_protocol(Response response, const GameAccess &access)
{
    return with_protocol(std::move(response), access);
}

/**
 * Add the routes of /api/players and /api/link
 */
void anteiku::players::add_routes(Router &router, const Config &config, SessionTable &sessions)
{
    anteiku::players::watch_sessions(sessions);

    auto add = [&router](const char *method, const char *path, anteiku::http::Handler handler)
    {
        anteiku::players::add_client_route(router, method, path, std::move(handler));
    };

    add("POST", "/api/players/register", [](const Request &request) { return http_call(request, register_player); });
    add("POST", "/api/players/login", [](const Request &request) { return http_call(request, login); });
    add("POST", "/api/players/guest", [](const Request &request) { return http_call(request, guest); });
    add("POST", "/api/players/upgrade", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return upgrade(access, body, bearer_token(request)); });
    });
    add("POST", "/api/players/logout", [](const Request &request) { return http_token_call(request, logout); });
    add("GET", "/api/players/me", [](const Request &request) { return http_token_call(request, me); });
    add("POST", "/api/link/session", [&config, &sessions](const Request &request) { return open_link(config, sessions, request); });

    // Where a browser reaches the modules over WebTransport, null when this server has none
    router.add("GET", "/api/link/webtransport", [](const Request &) { return Response{.body = json{{"webtransport", anteiku::webtransport::info()}}.dump()}; });
}

/**
 * Answer a message that came from the link server
 */
std::string anteiku::players::link_call(const std::string &game_id, std::string_view transport, std::string_view ip,
                                        const std::shared_ptr<anteiku::realtime::Channel> &channel, std::string_view message)
{
    anteiku::usage::cpu::Scope cpu(game_id);
    std::string protocol;
    std::vector<std::string> browser;
    std::string lane;

    auto reply = [&protocol, &browser, &lane](const Response &response)
    {
        json answer = {{"status", response.status}, {"body", json::parse(response.body)}};

        // Only said when the client is on the wrong road, so the usual packet stays small
        if (!protocol.empty())
        {
            answer["protocol"] = protocol;
        }

        if (!browser.empty())
        {
            answer["browser"] = browser;
        }

        if (!lane.empty())
        {
            answer["lane"] = lane;
        }

        return answer.dump();
    };

    // A game that stopped while this connection was open answers nothing more
    if (anteiku::players::clients_stopped(game_id))
    {
        return reply(error_response(403, "game_stopped"));
    }

    try
    {
        json body = json::parse(message, nullptr, false);

        if (!body.is_object())
        {
            return reply(error_response(400, "invalid_request"));
        }

        std::string method = text_field(body, "method");
        std::string module = method.substr(0, method.find('.'));
        bool data_call = module == "data";
        bool realtime_call = module == "realtime";
        bool plugin_call = module == "plugins";
        bool storage_call = module == "storage";
        bool cache_call = module == "cache";
        bool rooms_call = module == "rooms"; // Rooms run code, the key of plugins lets a client reach them
        auto access = anteiku::players::find_access_by_id(anteiku::db::thread_connection(), game_id,
                                                          rooms_call ? "plugins" : data_call || realtime_call || plugin_call || storage_call || cache_call ? module : "auth");

        if (!access)
        {
            return reply(error_response(401, "invalid_key"));
        }

        // A plugin with its own settings is let in by them, and its client keeps it on its own road
        if (plugin_call)
        {
            auto params = body.find("params");

            access = anteiku::plugins::call_access(*access, params != body.end() && params->is_object() ? *params : json::object());
            lane = anteiku::plugins::lane_of(*access);
        }

        // A browser on what it takes for TCP or UDP is on the right road already, it still hears the wish for a client that can do better
        if (access->mode != transport)
        {
            protocol = access->mode;

            if (over_link(*access))
            {
                browser = access->browser_modes;
            }
        }

        if (Response stop = refused(*access, ip, transport); stop.status != 0)
        {
            // A client that lost its access must not keep hearing, the ping brings it here
            if (realtime_call && stop.status == 403 && channel)
            {
                channel->clear();
            }

            return reply(stop);
        }

        std::string token = text_field(body, "token");
        auto params = body.find("params");
        json values = params != body.end() && params->is_object() ? *params : json::object();

        if (data_call)
        {
            return reply(anteiku::data::client_call(*access, method, values, token));
        }

        if (realtime_call)
        {
            return reply(anteiku::realtime::client_call(*access, method, values, token, channel));
        }

        if (plugin_call)
        {
            return reply(anteiku::plugins::client_call(*access, method, values, token));
        }

        if (storage_call)
        {
            return reply(anteiku::storage::client_call(*access, method, values, token));
        }

        if (cache_call)
        {
            return reply(anteiku::cache::client_call(*access, method, values, token));
        }

        if (rooms_call)
        {
            return reply(anteiku::rooms::client_call(*access, method, values, token));
        }

        if (method == "auth.register")
        {
            return reply(register_player(*access, values));
        }

        if (method == "auth.login")
        {
            return reply(login(*access, values));
        }

        if (method == "auth.guest")
        {
            return reply(guest(*access, values));
        }

        if (method == "auth.upgrade")
        {
            return reply(upgrade(*access, values, token));
        }

        if (method == "auth.me")
        {
            return reply(me(*access, token));
        }

        if (method == "auth.logout")
        {
            return reply(logout(*access, token));
        }

        return reply(error_response(404, "unknown_method"));
    }
    catch (const std::exception &error)
    {
        std::cerr << "link call failed: " << error.what() << std::endl;

        return reply(error_response(500, "server_error"));
    }
}

/**
 * Answer an upgrade to a WebSocket
 */
Response anteiku::players::socket_accept(const Request &request, std::string &game_id)
{
    anteiku::usage::cpu::Scope cpu;

    // A browser can't add headers to a WebSocket, the key comes in the address
    std::string module = request.query_value("module");
    std::string key = request.query_value("key");

    if (module.empty())
    {
        module = "realtime";
    }

    if (!anteiku::games::known_module(module) && !anteiku::games::plugin_key(module))
    {
        return error_response(400, "invalid_module");
    }

    auto access = own_road(anteiku::players::find_access(anteiku::db::thread_connection(), key, module), module);

    if (!access)
    {
        return error_response(401, "invalid_key");
    }

    if (Response stop = refused(*access, request.peer, ""); stop.status != 0)
    {
        return stop;
    }

    game_id = access->game_id;

    return {.status = 0};
}

/**
 * Answer a message that came from a WebSocket
 */
std::string anteiku::players::socket_message(const std::string &game_id, std::string_view ip, const std::shared_ptr<anteiku::realtime::Channel> &channel, std::string_view message,
                                            std::string_view transport)
{
    json body = json::parse(message, nullptr, false);
    json id = body.is_object() ? body.value("id", json(nullptr)) : json(nullptr);

    return R"({"id":)" + id.dump() + R"(,"reply":)" + anteiku::players::link_call(game_id, transport, ip, channel, message) + "}";
}
