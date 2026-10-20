#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/loop/event/event.hpp"

namespace engine::loop::event::ipc
{
    class IpcEventLoop : public Event
    {
    public:
        IpcEventLoop(engine::net::uring::Uring *uring, engine::thread::Thread *thread, engine::net::uring::dispatcher::tcp::TCP *tcp_dispatcher);

        void Start() override;
        engine::loop::Loop::Result Tick(int res, engine::net::uring::op::IoOp *box,
                                        bool has_more, bool is_notif,
                                        engine::net::connection::Connection *conn) override;

    private:
        /**
         * TCP Dispatcher
         */
        engine::net::uring::dispatcher::ipc::IPC *ipc_dispatcher_;
    };
}
