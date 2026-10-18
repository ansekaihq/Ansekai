#pragma once

/**
 * Sys modules
 */
#include <cstdint>

namespace engine::runtime::plugin
{
    class Plugin
    {
    public:
        /**
         * Constructor
         */
        Plugin(const char *path);

        void Start();
        void Tick();

    private:
    };
}