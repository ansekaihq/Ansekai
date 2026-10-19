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
#include "engine/net/uring/dispatcher/tcp/tcp.hpp"
#include "engine/net/uring/uring.hpp"
#include "engine/thread/thread.hpp"
#include "engine/loop/loop.hpp"

namespace engine::loop::protocols::tcp
{
    class TcpEventLoop
    {
    public:
        TcpEventLoop(engine::net::uring::Uring *uring, engine::thread::Thread *thread, engine::net::uring::dispatcher::tcp::TCP *tcp_dispatcher);

        void Start();
        engine::loop::Loop::Result Tick(int res,
                                        engine::net::uring::op::IoOp *box,
                                        bool has_more,
                                        bool is_notif,
                                        engine::net::connection::Connection *conn);

    private:
        const inline static std::string_view kName = "[TCP-EVENT-LOOP]";

        /**
         * Uring
         */
        engine::net::uring::Uring *uring_;

        /**
         * Thread
         */
        engine::thread::Thread *thread_;

        /**
         * TCP Dispatcher
         */
        engine::net::uring::dispatcher::tcp::TCP *tcp_dispatcher_;
    };
}
