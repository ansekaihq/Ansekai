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
#include "engine/thread/network/network-thread.hpp"
#include "engine/thread/runtime/runtime-thread.hpp"
#include "engine/loop/loop.hpp"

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
        const inline static std::string_view kName = "[ENGINE]";

        // Thread local thread, every thread object will be thread self
        thread_local static engine::thread::Thread *thread_;

        // Deploy all threads in here
        std::vector<std::thread> threads_;
    };
}