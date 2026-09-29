#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <filesystem>
#include <iostream>

#undef unix
namespace sys::unix::filesystem
{
    class Filesystem
    {
    public:
        static Filesystem Get(std::string_view path);

        double GetTotalSize();
        double GetFreeSize();

    private:
        const inline static std::string_view kName = "[SYS-FS]";

        /**
         * Base Data
         */
        double total_size_;
        double free_size_;
    };
}