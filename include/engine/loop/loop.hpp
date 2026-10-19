#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/net/uring/uring.hpp"

namespace engine
{
    namespace net::uring::dispatcher
    {
        namespace tcp
        {
            class TCP;
        } // namespace tcp

        namespace udp
        {
            class UDP;
        } // namespace udp
    }

    namespace loop::protocols::tcp
    {
        class TcpEventLoop;
    } // namespace loop

}

namespace engine::thread
{
    class Thread;
}

namespace engine::loop
{
    class Loop
    {
    public:
        /**
         * Tick Return Types
         */
        enum class Result
        {
            CONTINUE,
            BREAK
        };

        /**
         * Constructor
         */
        Loop(engine::thread::Thread &thread);

        /**
         * Setup Loop Settings
         */
        void Start();

        /**
         * Loop (While)
         */
        Result Tick();

        /**
         * Get Thread of this loop
         */
        engine::thread::Thread *GetThread();

    private:
        const inline static std::string_view kName = "[LOOP]";

        /**
         * Uring
         */
        engine::net::uring::Uring *uring_;

        /**
         * Thread
         */
        engine::thread::Thread *thread_;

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