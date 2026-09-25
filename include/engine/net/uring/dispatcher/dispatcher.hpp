#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

/**
 * Internal Anteiku modules
 */

namespace engine::net::uring::dispatcher
{
    class Dispatcher
    {
    public:
        /**
         * Recv/Read methods
         * Zero Copy RX
         */
        void ZcRX();

        /**
         * Read Fixed
         * Zero Copy Fallback
         * Not Every NIC Driver support Zero Copy for uring
         */
        void ReadFixed();

        /**
         * Write/Send methods
         * Zero Copy TX
         */
        void ZcTX();

    private:
        const std::string_view kName = "[THREAD]";
    };
}