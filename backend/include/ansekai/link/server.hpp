#pragma once

#include "ansekai/core/thread_pool.hpp"
#include "ansekai/link/sessions.hpp"
#include "ansekai/realtime/hub.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace ansekai::link
{
    // Runs a message of a client and gives its answer, it runs on the thread pool
    using Handler = std::function<std::string(const std::string &game_id, std::string_view transport, std::string_view ip,
                                              const std::shared_ptr<realtime::Channel> &channel, std::string_view message)>;

    struct Handlers
    {
        Handler run;

        // Takes a message nobody waits for at once, on the thread of the server; nothing when it has to run like the others
        std::function<std::optional<std::string>(const std::string &game_id, std::string_view message)> quick;
        std::function<Turn(const std::string &game_id, std::string_view message)> turn;

        // The answer of a message that finds no room
        std::function<std::string(const std::string &game_id, std::string_view message)> refusal;
    };

    struct ServerOptions
    {
        std::string address = "127.0.0.1";
        uint16_t tcp_port = 4001;
        uint16_t udp_port = 4002;
        std::size_t address_limit = 256; // TCP connections one address has at once
    };

    // The Self protocol over TCP and UDP, Tsunagi moves the bytes and everything above them lives here
    //
    // Packet: version (1), session id (16), counter (8), sealed message
    // Message: kind (1), message id (4), JSON
    // TCP adds the size of the packet (4) to the front, numbers are big endian
    //
    // A UDP client sends a message again until its answer comes, a repeated message only repeats the answer. Moves, inputs and pongs of a room are sent once
    //
    // The server can start a message too, a push has id zero and no answer, a lost one is found by its revision
    class Server
    {
    public:
        Server(ServerOptions options, SessionTable &sessions, Handlers handlers);

        // Serve on the current thread
        void run();

    private:
        ServerOptions options_;
        SessionTable &sessions_;
        Handlers handlers_;
        core::ThreadPool blocking_;
    };
} // namespace ansekai::link
