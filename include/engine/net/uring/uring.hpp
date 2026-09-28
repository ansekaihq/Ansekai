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
         * IO Uring
         * uring_ object
         */
        struct io_uring uring_;

        /**
         * ZCRX Settings (This are is temporary, just for test)
         */
    };
} // namespace engine::net::uring
