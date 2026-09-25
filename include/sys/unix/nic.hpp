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

namespace sys
{
    namespace Unix
    {
        class Nic
        {
        private:
            const std::string_view kName = "[NIC]";
        };
    } // namespace Unix
} // namespace Sys