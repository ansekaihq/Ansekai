#pragma once

#include <fmt/core.h>
#include <fmt/color.h>

#include "config/config.hpp"
#include "engine/thread/thread.hpp"

#define _NAME           "[ENGINE]"
#define _LOGGING        config::Config::is_logging_

namespace engine
{
    class Engine
    {
    public:
        void Init();
    };
} // namespace Engine
