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
        void Tick();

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
    };
}