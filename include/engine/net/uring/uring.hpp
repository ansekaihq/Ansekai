#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <sys/mman.h>
#include <liburing.h>
#include <net/if.h>
#include <unistd.h>
#include <cstring>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/thread/thread.hpp"
#include "engine/thread/runtime/runtime-thread.hpp"
#include "engine/thread/network/network-thread.hpp"
#include "sys/unix/huge-pages/huge-pages.hpp"
#include "sys/unix/mmap/mmap.hpp"
#include "sys/unix/nic.hpp"
#include "data/structures/ring/index_ring.hpp"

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

        /**
         * Buffer Pool Settings
         */
        void *GetArea();

        size_t GetBufferSize();
        size_t GetBufferCount();

        /**
         * RX Pool
         */
        data::structures::ring::IndexRing *GetRXPool();

    private:
        const inline static std::string_view kName = "[URING]";

        // ========= functions =========
        /**
         * Setup ZCRX
         */
        bool SetupZCRX();
        // ========= functions =========

        /**
         * IO Uring
         * uring_ object
         */
        struct io_uring uring_;

        /**
         * Thread
         */
        engine::thread::Thread *thread_;

        /**
         * Buffer Area & Pool Size Settings
         */
        void *area_;

        data::structures::ring::IndexRing *rx_pool_;

        size_t buffer_size_;
        size_t buffer_count_;
    };
} // namespace engine::net::uring
