#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/link/sessions.hpp"
#include "ansekai/players/players.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace ansekai::players
{
    // Add the routes of /api/players and /api/link, game clients call them with the key of their game
    // The config and the table must live as long as the router
    void add_routes(http::Router &router, const core::Config &config, link::SessionTable &sessions);

    // Hand out a key for TCP or UDP after the checks of the caller, the session runs its messages as session_game
    http::Response link_session(const core::Config &config, link::SessionTable &sessions, const http::Request &request, const GameAccess &access, const std::string &session_game);

    // Add a route for game clients, browser games on other addresses can reach it
    void add_client_route(http::Router &router, const char *method, const char *path, http::Handler handler);

    // Add the headers that let browser games on other addresses read a response
    http::Response client_cors(http::Response response);

    // Every connection reaches every module, a client on another one hears where the module wants it
    http::Response with_protocol(http::Response response, const GameAccess &access);

    // Answer the preflight of a route for game clients, a streaming route adds its own answer this way
    void add_client_preflight(http::Router &router, const char *path);

    // Get what the key of a request says about a module of its game
    std::optional<GameAccess> request_access(const http::Request &request, const std::string &module);

    // Get the token of a request, empty if it has none
    std::string_view request_token(const http::Request &request);

    // Ask if a client can reach a module, status zero means yes, this comes before anything costly
    // An empty transport skips the check of the connection, a key for TCP or UDP is always asked for over HTTPS
    http::Response check_gate(const GameAccess &access, std::string_view ip, std::string_view transport = "http");

    // Tell a client on another connection where the module wants it
    http::Response name_protocol(http::Response response, const GameAccess &access);

    // Answer a message that came from the link server
    std::string link_call(const std::string &game_id, std::string_view transport, std::string_view ip,
                          const std::shared_ptr<realtime::Channel> &channel, std::string_view message);

    // Answer an upgrade to a WebSocket, status zero means yes
    http::Response socket_accept(const http::Request &request, std::string &game_id);

    // Answer a message that came from a WebSocket, or from a WebTransport session that speaks the same
    std::string socket_message(const std::string &game_id, std::string_view ip, const std::shared_ptr<realtime::Channel> &channel, std::string_view message,
                               std::string_view transport = "websocket");
} // namespace ansekai::players
