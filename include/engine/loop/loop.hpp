#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

/**
 * Internal Anteiku modules
 */
#include "engine/net/uring/uring.hpp"
#include "config/config.hpp"

namespace engine::loop
{
    class Loop
    {
    public:
        /**
         * Constructor
         */
        Loop(int thread_id);

        /**
         * Setup Loop Settings
         */
        void Start();

        /**
         * Loop (While)
         */
        void Tick();

    private:
        const inline static std::string_view kName = "[LOOP]";

        /**
         * Uring
         */
        engine::net::uring::Uring *uring_;

        /**
         * Thread
         */
        int thread_id_;
    };
}