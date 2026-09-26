#pragma once

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/net/socket/socket.hpp"

namespace engine::net::connection
{
    class Connection
    {
    public:
        /**
         * Constructor
         */
        Connection();

        /**
         * Destructor
         */
        ~Connection();

        /**
         * Socket Operations
         * Get Socket
         */
        engine::net::socket::Socket &GetSocket();

    private:
        const inline static std::string_view kName = "[CONNECTION]";

        /**
         * Connection Socket
         */
        engine::net::socket::Socket *socket_;
    };
}