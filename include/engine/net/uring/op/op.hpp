#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

/**
 * Internal Anteiku modules
 */
#include "engine/net/socket/socket.hpp"

namespace engine::net::uring::op
{
    class IoOp
    {
    public:
        /**
         * Op Types
         * Our Model; Accept and RX (Recv/Read) methods is Multishot, and TX (Write/Send) methods is Single-Shot
         */
        enum class Type
        {
            ACCEPT,     // Multishot
            ZCRX,       // Multishot
            READ_FIXED, // Multishot
            ZCTX        // Single-Shot
        };

        /**
         * Get & Set File Descriptor
         */
        void SetFileDescriptor(int fd);
        int GetFileDescriptor();

        /**
         * Get & Set Type
         */
        void SetType(Type type);
        Type GetType();

        /**
         * Get & Set Mode
         */
        void SetMode(engine::net::socket::Socket::Mode mode);
        engine::net::socket::Socket::Mode GetMode();

        /**
         * Set Pool IDX
         */
        void SetIDX(int64_t idx);
        int64_t GetIDX();

    private:
        const inline static std::string_view kName = "[IO-OP]";

        /**
         * Features
         */
        int fd_;

        int64_t idx_;

        Type type_;                              // Op Type
        engine::net::socket::Socket::Mode mode_; // Socket Mode (UDP, TCP)
    };
}