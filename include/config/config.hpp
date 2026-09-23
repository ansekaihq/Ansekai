#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <thread>

// clang-format off
#define _NAME           "[CONFIG]"
#define _LOGGING        config::Config::is_logging_
// clang-format on

namespace config
{
    class Config
    {
    public:
        /**
         * Functions
         * Set Thread Count
         */
        void SetConcurrentThreadCount(int thread_count);

        /**
         * Set Logging
         */
        void SetLogging(bool is_logging);

        /*
        ==========================================
        ============ Static Variables ============
        ==========================================
        */

        /**
         * Program will run on how many threads
         */
        static int thread_count_;
        /**
         * Enable logs or not
         */
        static bool is_logging_;
    };
} // namespace config
