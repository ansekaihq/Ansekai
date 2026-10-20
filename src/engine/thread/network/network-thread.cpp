#include "engine/thread/network/network-thread.hpp"

/**
 * Usings
 */
using NetworkThread = engine::thread::network::NetworkThread;
using Socket = engine::net::socket::Socket;
using Loop = engine::loop::Loop;
using NetworkLoop = engine::loop::network::NetworkLoop;
using Config = config::Config;

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/loop/loop.hpp"
#include "engine/loop/network-loop/network-loop.hpp"

/**
 * Constructor
 */
NetworkThread::NetworkThread(int thread_id) : Thread(thread_id)
{
}

void NetworkThread::Init()
{
    SetThreadType(Type::NETWORK);

    if (Config::GetLogging())
        fmt::println("{} {} Network Thread {} initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, "{}", kName),
                     fmt::format(fg(fmt::color::light_green) | fmt::emphasis::faint, "[{}]", std::this_thread::get_id()),
                     fmt::format(fg(fmt::color::cornsilk) | fmt::emphasis::bold, "{}", GetThreadId()));

    tcp_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::TCP);
    tcp_socket_->Init();

    udp_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::UDP);
    udp_socket_->Init();

    loop_ = new NetworkLoop(*this);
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