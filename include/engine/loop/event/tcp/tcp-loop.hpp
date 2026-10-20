#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/loop/event/event.hpp"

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
        /**
         * TCP Dispatcher
         */
        engine::net::uring::dispatcher::tcp::TCP *tcp_dispatcher_;
    };
}
