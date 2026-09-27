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
    // Use Connection Object for just TCP connections
    socket_ = new Socket(Socket::Type::CONNECTOR, Socket::Mode::TCP);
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