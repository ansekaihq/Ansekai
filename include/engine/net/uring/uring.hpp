#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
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
    };
} // namespace engine::net::uring
