#pragma once

#include "ansekai/core/config.hpp"

#include <stop_token>

// systemd restarts a server that hangs: while the server answers its own /api/health it tells systemd it lives.
// The service sets WatchdogSec, without it there is nobody to tell and this does nothing
namespace ansekai::core::watchdog
{
    // Ask the server and tell systemd until the stop, on the current thread
    void run(std::stop_token stop, const Config &config);
} // namespace ansekai::core::watchdog
