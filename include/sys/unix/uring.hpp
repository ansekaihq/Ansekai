#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <liburing.h>

#undef unix
namespace sys::unix
{
    class Uring
    {
    public:
        static bool CheckKernelSupportedUringCalls();

    private:
        const inline static std::string_view kName = "[SYS-URING]";
    };
}