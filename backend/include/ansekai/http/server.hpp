#pragma once

#include "ansekai/core/places.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/http/stream.hpp"
#include "ansekai/realtime/hub.hpp"
#include "ansekai/tls/tls.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace ansekai::http
{
    struct ServerOptions
    {
        std::string address = "127.0.0.1"; // The panel stays behind the frontend, it doesn't face the internet
        uint16_t port = 4000;
        unsigned workers = 0; // Zero means one for every physical core
        unsigned blocking_threads = 8; // Database connections and password hashes at the same time
        std::size_t blocking_queue = 1024; // Blocking requests that can wait, the next ones get a 503
        std::chrono::seconds socket_quiet{90}; // A WebSocket that answers no ping this long is gone, a phone that lost its network never says so
        std::size_t address_limit = 256;  // Connections one address has at once, those of this machine aren't counted: Caddy brings everyone
        std::string tls_certificate = {}; // Empty keeps the TLS port closed
        std::string tls_key = {};
        std::string tls_address = "127.0.0.1"; // Game clients reach this port from outside
        uint16_t tls_port = 4443;
    };

    // WebSocket clients, both functions run on the thread pool
    struct Sockets
    {
        // Answer an upgrade, status zero with the game filled in means yes
        std::function<Response(const Request &request, std::string &game_id)> accept;

        // Run a message and give what to send back, nothing goes back when it is empty
        // A binary message is one of a room, an answer to it that starts with a byte from 0x80 goes back binary too
        std::function<std::string(const std::string &game_id, std::string_view ip, const std::shared_ptr<realtime::Channel> &channel, std::string_view message, bool binary)>
            message;

        // Should the WebSockets of a game close now, like when it was deleted, the workers look every few seconds
        std::function<bool(const std::string &game_id)> closed = nullptr;

        // A file on a WebSocket of its own at /api/socket/file, its first message is the head, then the bytes go like the body of HTTP
        // It runs on the thread pool, body_size is set to the bytes of an upload, a response means no
        std::function<std::expected<std::shared_ptr<Exchange>, Response>(std::string_view head, const std::string &peer, bool secure, StreamContext context, uint64_t &body_size)>
            file = nullptr;

        // An upgrade that needs no thread, like one with the ticket of a room: it runs on the network thread, empty sends it to the pool
        std::function<std::optional<Response>(const Request &request, std::string &game_id)> accept_quick = nullptr;

        // A message that needs no thread, like an input of a room: it runs on the network thread and must never wait
        // Empty means that the message goes to the pool, an empty answer means nothing goes back
        std::function<std::optional<std::string>(const std::string &game_id, std::string_view message, bool binary)> quick = nullptr;

        // The answer to a message the thread pool had no room for: busy for a call, nothing for an input, a pong or an ack
        // The connection stays, a full queue never costs a player its room
        std::function<std::string(const std::string &game_id, std::string_view message, bool binary)> refuse = nullptr;

        // The game of a key that was checked lately, empty for any other: requests of a game stand in line as its own, it runs on the network thread
        std::function<std::string(std::string_view key)> game_of = nullptr;

        // The game a socket counts for, the messages of all players of a room stand in line as the game of the room
        std::function<std::string(const std::string &game_id)> counts_for = nullptr;
    };

    // Get the address of the other side of a socket, empty if the system doesn't know
    std::string peer_address(int fd);

    // Requests that ran on the thread pool since the last call: all of them, the ones that failed with a 5xx and the ones that took over a second
    struct Counts
    {
        uint64_t requests = 0;
        uint64_t failed = 0;
        uint64_t slow = 0;
    };

    Counts take_counts();

    // The secret Caddy, the panel and the docs of this machine send in X-Ansekai-Frontend, install.sh makes it. Set once before the server starts,
    // empty trusts no one: no request names its visitor and none is this machine
    void set_frontend_secret(std::string secret);

    // Did Caddy, the panel or the docs of this machine send it: a connection of this machine with the secret.
    // A proxy that passes the headers of its visitors on is of this machine too, so the address alone never says it
    bool from_frontend(const std::string &peer, const Request &request);

    // Who sent a request: Caddy or the panel of this machine names its visitor in X-Ansekai-Client, anyone else is the address of its connection
    // Limits and lists of addresses then see players behind the proxy one by one, not all of them as this machine
    std::string visitor(const std::string &peer, const Request &request);

    // HTTP server on Tsunagi, every worker has its own loop
    class Server
    {
    public:
        explicit Server(ServerOptions options);

        // Get the routes, they must be ready before run()
        Router &router();

        // Set what serves WebSocket clients, it must be ready before run()
        void set_sockets(Sockets sockets);

        // Serve until the process ends
        void run();

    private:
        // Serve on the current thread
        void work();

        ServerOptions options_;
        Router router_;
        Sockets sockets_;
        core::Places places_;
        core::ThreadPool blocking_;
        std::unique_ptr<tls::Context> tls_;
    };
} // namespace ansekai::http
