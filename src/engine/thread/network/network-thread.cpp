#include "engine/thread/network/network-thread.hpp"

/**
 * Usings
 */
using NetworkThread = engine::thread::network::NetworkThread;
using Socket = engine::net::socket::Socket;
using Loop = engine::loop::Loop;

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/loop/loop.hpp"

/**
 * Constructor
 */
NetworkThread::NetworkThread(int thread_id) : Thread(thread_id)
{
}

void NetworkThread::Init()
{
    tcp_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::TCP);
    tcp_socket_->Init();

    udp_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::UDP);
    udp_socket_->Init();

    loop_ = new Loop(*this);
    loop_->Start();
}

/**
 * Sockets
 * TCP & UDP
 */
Socket *NetworkThread::GetTCPSocket()
{
    return tcp_socket_;
}

Socket *NetworkThread::GetUDPSocket()
{
    return udp_socket_;
}

/**
 * Get Loop
 */
Loop *NetworkThread::GetLoop()
{
    return loop_;
}