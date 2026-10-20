#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/loop/loop.hpp"

namespace engine::loop::network
{
    class NetworkLoop : public Loop
    {
    public:
        NetworkLoop(engine::thread::Thread &thread);

        /**
         * Start Loop Settings
         */
        void Start() override;

        /**
         * Loop (While)
         */
        Result Tick() override;

    private:
        /**
         * Dispatchers
         */
        engine::net::uring::dispatcher::tcp::TCP *tcp_dispatcher_;
        engine::net::uring::dispatcher::udp::UDP *udp_dispatcher_;

        /**
         * TCP & UDP Loops
         */
        engine::loop::protocols::tcp::TcpEventLoop *tcp_event_loop_;
    };
}