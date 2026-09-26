#pragma once

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"

namespace engine::net::socket
{
    class Socket
    {
    public:
        void Close();

    private:
        const inline static std::string_view kName = "[SOCKET]";

        int fd_ = 0;
    };
}