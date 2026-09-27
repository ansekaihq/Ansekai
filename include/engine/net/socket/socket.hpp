#pragma once

/**
 * Sys modules
 */
#include <sys/socket.h>
#include <arpa/inet.h>
#include <cstdint>
#include <cstring>
#include <fcntl.h>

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
         * Get & Set FD
         */
        void SetFileDescriptor(int fd);
        int GetFileDescriptor();

        /**
         * Make Non Blocking Socket
         */
        void MakeNonBlocking();

    private:
        const inline static std::string_view kName = "[SOCKET]";

        /**
         * File Descriptor
         */
        int fd_ = 0;

        /**
         * Socket Settings
         */
        Type type_;
        Mode mode_;

        /**
         * Is Self Structured
         */
        bool is_self_structured_ = false;
    };
}