#include "engine/net/connection/connection.hpp"

/**
 * Usings
 */
using Connection = engine::net::connection::Connection;
using Socket = engine::net::socket::Socket;

/**
 * Constructor
 */
Connection::Connection()
{
    socket_ = new engine::net::socket::Socket();
}

/**
 * Destructor
 */
Connection::~Connection()
{
    if (socket_ != nullptr)
        socket_->Close();
}

/**
 * Get Socket
 */
Socket &Connection::GetSocket()
{
    return *socket_;
}