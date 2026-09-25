#include "engine/net/connection/connection.hpp"

/**
 * Constructor
 */
engine::net::connection::Connection::Connection()
{
    socket_ = new engine::net::socket::Socket();
}

/**
 * Destructor
 */
engine::net::connection::Connection::~Connection()
{
    if (socket_ != nullptr)
        socket_->Close();
}

/**
 * Get Socket
 */
engine::net::socket::Socket &engine::net::connection::Connection::GetSocket()
{
    return *socket_;
}