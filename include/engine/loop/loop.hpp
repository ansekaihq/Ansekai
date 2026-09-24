#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <liburing.h>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"

// clang-format off
#define _NAME           "[LOOP]"
#define _LOGGING        config::Config::is_logging_
// clang-format on

namespace engine
{
    namespace loop
    {
        class Loop
        {
        public:
            /**
             * Setup Loop Settings
             */
            void Start();

            /**
             * Loop (While)
             */
            void Tick();

        private:
            /**
             * Uring
             */
            struct io_uring *uring_;
        };
    } // namespace loop
} // namespace engine
