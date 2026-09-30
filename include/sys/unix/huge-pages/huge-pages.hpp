#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <iostream>
#include <fstream>
#include <sstream>

#undef unix
namespace sys::unix::huge_pages
{
    class HugePages
    {
    public:
        static int NrHugePages();

    private:
        
    };
}
