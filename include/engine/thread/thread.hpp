#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <fmt/std.h>
#include <unordered_map>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/loop/loop.hpp"

// clang-format off
#define _NAME           "[THREAD]"
#define _LOGGING        config::Config::is_logging_
// clang-format on

namespace engine
{
    namespace thread
    {
        class Thread
        {
        public:
            /**
             * Constructor
             */
            Thread(int thread_id);

            /**
             * Initialization Thread
             */
            void Init();

            /**
             * Get Loop
             */
            engine::loop::Loop *GetLoop();

        private:
            /**
             * Thread main loop
             */
            engine::loop::Loop *loop_;

            /**
             * Thread settings
             * Thread ID
             */
            int id_ = 0;
        };
    } // namespace thread
} // namespace engine
