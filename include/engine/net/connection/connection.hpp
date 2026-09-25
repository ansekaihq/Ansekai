#pragma once

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"

namespace engine
{
    namespace net
    {
        namespace connection
        {
            class Connection
            {
            public:
            private:
                const std::string_view kName = "[CONNECTION]";
            };
        } // namespace connection
    } // namespace net
} // namespace engine
