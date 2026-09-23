#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"

// clang-format off
#define _NAME           "[NIC]"
#define _LOGGING        config::Config::is_logging_
// clang-format on

namespace sys
{
    namespace Unix
    {
        class Nic
        {
        };
    } // namespace Unix
} // namespace Sys