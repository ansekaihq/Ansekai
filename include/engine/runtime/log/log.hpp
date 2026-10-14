#pragma once

/**
 * Include Anteiku modules
 */

namespace engine::runtime::log
{
    class Log
    {
    public:
        static void Print(const char *msg);
        static void Err(const char *msg);
    };
}