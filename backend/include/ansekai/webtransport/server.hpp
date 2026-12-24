#pragma once

#include "ansekai/http/stream.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace ansekai::http
{
    class Router;
} // namespace ansekai::http

// WebTransport for rooms: HTTP/3 over QUIC on UDP, a browser reaches a room with it like a game in Node does with UDP
// A player opens a stream for what must arrive, the state and the pings of the room come as datagrams that may get lost
// The same server takes the calls of members over QUIC when it has a router for them, each call on a stream of its own
namespace ansekai::webtransport
{
    inline constexpr std::string_view kPath = "/api/rooms/webtransport";
    inline constexpr std::string_view kModulePath = "/api/webtransport"; // The modules, like /api/socket of the WebSocket

    struct Options
    {
        std::string address;
        uint16_t port = 0;
        std::string certificate; // The files of TLS, the same ones HTTPS uses, empty makes one for this run that members don't check
        std::string key;
        bool rooms = true;                       // WebTransport for players
        const http::Router *peers = nullptr;     // Calls of members, they go to this router like ones over HTTP
        std::size_t address_limit = 256;         // Connections one address has at once

        // The key of the member of this name when it signed the secret only the two ends of this connection share with it, empty for anybody else.
        // Before that nothing of a call is kept
        std::function<std::string(std::string_view name, std::string_view signature, std::string_view secret)> member = nullptr;

        // The key every member has now, by its name: a connection of one that was taken out or has another key closes
        std::function<std::map<std::string, std::string>()> member_keys = nullptr;

        // A file on a stream of its own in a session of the modules, its head then its bytes like the body of HTTP, it runs on the thread pool
        std::function<std::expected<std::shared_ptr<http::Exchange>, http::Response>(std::string_view head, const std::string &peer, bool secure, http::StreamContext context,
                                                                                   uint64_t &body_size)>
            files = nullptr;
    };

    class Server
    {
    public:
        // Throws std::runtime_error when the certificate can't be loaded or the port can't be bound
        explicit Server(Options options);

        // Destructor
        ~Server();

        Server(const Server &) = delete;
        Server &operator=(const Server &) = delete;

        // Serve on the current thread until stop()
        void run();

        // Any thread
        void stop();

        struct State; // What the loop of the server holds, only server.cpp knows it

    private:
        std::unique_ptr<State> state_;
    };

    // What a client needs to reach this server, null while it isn't running
    // The hash of the certificate comes only for one a browser can pin: made by itself, ECDSA and good for 14 days at most
    nlohmann::json info();
} // namespace ansekai::webtransport
