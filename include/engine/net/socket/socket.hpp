#pragma once

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"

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
                const std::string_view kName = "[SOCKET]";
            };
        } // namespace socket
    } // namespace net
} // namespace engine
