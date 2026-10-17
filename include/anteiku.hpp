#pragma once

// Tests
#include <dlfcn.h>
#include "ffi.h"

/**
 * Sys modules
 */
#include <iostream>

#include <fmt/core.h>
#include <fmt/color.h>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/engine.hpp"
#include "sys/unix/huge-pages/huge-pages.hpp"
#include "sys/unix/uring.hpp"
#include "sys/unix/nic.hpp"

#include "engine/runtime/contexts/database/database.hpp"

class Anteiku
{
public:
    /**
     * Initialization Anteiku
     * Main Init func
     */
    static void Init();

    // Tests
    typedef void (*StartPluginFn)(engine::runtime::contexts::database::Database *);

private:
    const inline static std::string_view kName = "[ANTEIKU]";

    // Global Main Engine
    static engine::Engine *engine_;
};