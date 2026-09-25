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
            const std::string_view kName = "[LOOP]";

            /**
             * Uring
             */
            struct io_uring *uring_;
        };
    } // namespace loop
} // namespace engine
