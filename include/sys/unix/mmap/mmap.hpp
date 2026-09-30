#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <sys/mman.h>
#include <net/if.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <iostream>
#include <fstream>
#include <sstream>

/**
 * Internal Anteiku modules
 */
#include "sys/unix/huge-pages/huge-pages.hpp"

#undef unix
namespace sys::unix::mmap
{
    class Mmap
    {
    public:
        static void *CreateMmap(ssize_t size);

    private:
        const inline static std::string_view kName = "[SYS-MMAP]";
    };
}