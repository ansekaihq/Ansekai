#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <vector>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/thread/thread.hpp"
#include "engine/loop/loop.hpp"

// clang-format off
#define _NAME           "[ENGINE]"
#define _LOGGING        config::Config::is_logging_
// clang-format on

namespace engine
{
    class Engine
    {
    public:
        /**
         * Initialization Engine
         */
        void Init();

    private:
        // Thread local thread, every thread object will be thread self
        thread_local static engine::thread::Thread *thread_;

        // Deploy all threads in here
        std::vector<std::thread> threads_;
    };
} // namespace Engine
