#pragma once

/**
 * Sys modules
 */
#include <unordered_map>

/**
 * Internal Anteiku modules
 */
#include "engine/runtime/plugin/plugin.hpp"

namespace engine::runtime
{
    class Runtime
    {
    public:
        /**
         * Constructor
         */
        Runtime();

        /**
         * Plugin Management
         * Register an plugin with uid (we will go to cassandra for plugin)
         */
        void RegisterPlugin();
        /**
         * Take the exist plugin from path
         */
        engine::runtime::plugin::Plugin *GetPlugin();

    private:
        /**
         * Plugins map
         */
        std::unordered_map<const char *, engine::runtime::plugin::Plugin> plugins_;
    };
}