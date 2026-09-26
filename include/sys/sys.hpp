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
    class Sys
    {
    private:
        const inline static std::string_view kName = "[SYS]";
    };
} // namespace Sys
