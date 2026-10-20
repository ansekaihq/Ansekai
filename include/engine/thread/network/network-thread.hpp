#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/thread/thread.hpp"

namespace engine::thread::network
{
    class NetworkThread : engine::thread::Thread
    {
    public:
        NetworkThread(int thread_id);

        void Init() override;

        /**
         * Sockets
         * TCP & UDP
         */
        engine::net::socket::Socket *GetTCPSocket();
        engine::net::socket::Socket *GetUDPSocket();

        /**
         * Get Loop
         */
        engine::loop::Loop *GetLoop() override;

    private:
        const inline static std::string_view kName = "[NETWORK-THREAD]";

        /**
         * Tcp and Udp Listener Sockets
         */
        engine::net::socket::Socket *tcp_socket_;
        engine::net::socket::Socket *udp_socket_;

        /**
         * Thread main loop
         */
        engine::loop::network::NetworkLoop *loop_;
    };
}