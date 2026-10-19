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
#include "engine/thread/thread.hpp"
#include "engine/thread/network/network-thread.hpp"
#include "engine/net/uring/uring.hpp"
#include "engine/net/connection/connection.hpp"

namespace engine::net::uring::dispatcher
{
    class Dispatcher
    {
    public:
        /**
         * Constructor
         */
        Dispatcher(engine::net::uring::Uring *uring, engine::thread::Thread *thread);

        /**
         * Accept methods
         */
        virtual void Accept(int op);
        virtual void Accept();

        /**
         * Recv/Read methods
         * Zero Copy RX
         */
        virtual void ZcRX(engine::net::connection::Connection *conn);

        /**
         * Read Fixed
         * Zero Copy Fallback
         * Not Every NIC Driver support Zero Copy for uring
         */
        virtual void ReadFixed(engine::net::connection::Connection *conn);

        /**
         * Write/Send methods
         * Zero Copy TX
         */
        virtual void ZcTX(engine::net::connection::Connection *conn);

        /**
         * Create and take Submission Queue Entry (SQE)
         */
        struct io_uring_sqe *GetSqe();

        /**
         * Into Box and From Box for io uring sqe's
         */
        uint64_t OpIntoBox(int fd, engine::net::uring::op::IoOp::Type type, int64_t idx);
        engine::net::uring::op::IoOp *OpFromBox(int box_id);

        /**
         * Get Thread Object
         */
        engine::thread::Thread *GetThread();

        /**
         * Get & Set Dispatcher Type
         */
        void SetMode(engine::net::socket::Socket::Mode mode);
        engine::net::socket::Socket::Mode GetMode();

        /**
         * IO Uring
         */
        engine::net::uring::Uring *GetUring();

    private:
        const inline static std::string_view kName = "[DISPATCHER]";

        /**
         * io_uring
         */
        engine::net::uring::Uring *uring_;

        /**
         * Thread of this dispatcher
         */
        engine::thread::Thread *thread_;

        /**
         * Disptacher Mode
         */
        engine::net::socket::Socket::Mode mode_;
    };
}