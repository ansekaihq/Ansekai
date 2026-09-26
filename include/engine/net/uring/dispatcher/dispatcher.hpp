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
#include "engine/net/uring/uring.hpp"

namespace engine::net::uring::dispatcher
{
    class Dispatcher
    {
    public:
        /**
         * Constructor
         */
        Dispatcher(engine::net::uring::Uring *uring);

        /**
         * Accept methods
         */
        virtual void Accept();

        /**
         * Recv/Read methods
         * Zero Copy RX
         */
        virtual void ZcRX();

        /**
         * Read Fixed
         * Zero Copy Fallback
         * Not Every NIC Driver support Zero Copy for uring
         */
        virtual void ReadFixed();

        /**
         * Write/Send methods
         * Zero Copy TX
         */
        virtual void ZcTX();

        /**
         * Create and take Submission Queue Entry (SQE)
         */
        struct io_uring_sqe *GetSqe();

        /**
         * Into Box and From Box for io uring sqe's
         */

    private:
        const inline static std::string_view kName = "[DISPATCHER]";

        /**
         * io_uring
         */
        engine::net::uring::Uring *uring_;
    };
}