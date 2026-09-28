#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <sys/mman.h>
#include <net/if.h>
#include <liburing.h>
#include <cstring>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/thread/thread.hpp"
#include "sys/unix/mmap/mmap.hpp"
#include "sys/unix/nic.hpp"

namespace engine::net::uring
{
    class Uring
    {
    public:
        /**
         * Constructor
         */
        Uring(engine::thread::Thread *thread);

        struct io_uring *GetUring();

    private:
        const inline static std::string_view kName = "[URING]";

        // ========= PRIVATE =========
        /**
         * Setup ZCRX
         */
        bool SetupZCRX();
        // ========= PRIVATE =========

        /**
         * IO Uring
         * uring_ object
         */
        struct io_uring uring_;

        /**
         * Thread
         */
        engine::thread::Thread *thread_;
    };
} // namespace engine::net::uring
