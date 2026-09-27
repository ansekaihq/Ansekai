#pragma once

/**
 * Sys modules
 */
#include <sys/socket.h>
#include <arpa/inet.h>
#include <cstdint>
#include <cstring>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"

namespace engine::net::socket
{
    class Socket
    {
    public:
        enum class Type
        {
            LISTENER,
            CONNECTOR
        };

        enum class Mode
        {
            UDP,
            TCP
        };

        Socket(Type type, Mode mode);

        void Init();
        void Close();

        /**
         * Get FD
         */
        int GetFileDescriptor();

    private:
        const inline static std::string_view kName = "[SOCKET]";

        int fd_ = 0;

        Type type_;
        Mode mode_;
    };
}