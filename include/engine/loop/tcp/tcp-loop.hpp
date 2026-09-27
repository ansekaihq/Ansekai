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
#include "engine/thread/thread.hpp"
#include "engine/net/uring/uring.hpp"
#include "engine/loop/loop.hpp"

namespace engine::loop::tcp
{
    class TcpEventLoop
    {
    public:
        TcpEventLoop(engine::net::uring::Uring *uring, engine::thread::Thread *thread);

        void Start();
        engine::loop::Loop::Result Tick(int res, engine::net::uring::op::IoOp *box);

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
    };
}
