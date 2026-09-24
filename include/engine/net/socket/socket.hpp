#pragma once

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"

// clang-format off
#define _NAME           "[SOCKET]"
#define _LOGGING        config::Config::is_logging_
// clang-format on

namespace engine
{
    namespace net
    {
        namespace socket
        {
            class Socket
            {
            public:
                void Close();

            private:
            };
        } // namespace socket
    } // namespace net
} // namespace engine
