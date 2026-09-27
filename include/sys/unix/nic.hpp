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

#undef unix
namespace sys::unix
{
    class Nic
    {
    public:
        static bool CheckNICIsSupportedZCRX();

    private:
        const inline static std::string_view kName = "[SYS-NIC]";
    };
}