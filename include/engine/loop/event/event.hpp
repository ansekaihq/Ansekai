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

namespace engine::loop::event
{
    class Event
    {
    public:
        Event(engine::net::uring::Uring *uring, engine::thread::Thread *thread, engine::net::uring::dispatcher::tcp::TCP *tcp_dispatcher);

        virtual void Start();
        virtual engine::loop::Loop::Result Tick(int res, engine::net::uring::op::IoOp *box,
                                                bool has_more, bool is_notif,
                                                engine::net::connection::Connection *conn);

        engine::net::uring::Uring *GetUring();
        engine::thread::Thread *GetThread();

    private:
        const inline static std::string_view kName = "[EVENT-LOOP]";

        /**
         * Uring
         */
        engine::net::uring::Uring *uring_;

        /**
         * Thread
         */
        engine::thread::Thread *thread_;
    };
}