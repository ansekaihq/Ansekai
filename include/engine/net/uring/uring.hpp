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
        Uring();

        struct io_uring *GetUring();

    private:
        const inline static std::string_view kName = "[URING]";

        /**
         * Private Functions
         * Setup ZCRX
         */
        bool SetupZCRX();

        /**
         * IO Uring
         * uring_ object
         */
        struct io_uring uring_;
    };
} // namespace engine::net::uring
