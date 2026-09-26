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

namespace sys::nic
{
    class Nic
    {
    private:
        const inline static std::string_view kName = "[NIC]";
    };
}