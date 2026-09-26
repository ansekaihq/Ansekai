#include "engine/thread/thread.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Thread = engine::thread::Thread;
using Loop = engine::loop::Loop;
using Socket = engine::net::socket::Socket;

/**
 * Constructor
 */
Thread::Thread(int thread_id) : id_(thread_id) {}

void Thread::Init()
{
    if (Config::GetLogging())
        fmt::println("{} {} Thread {} initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, "{}", kName),
                     fmt::format(fg(fmt::color::light_green) | fmt::emphasis::faint, "[{}]", std::this_thread::get_id()),
                     fmt::format(fg(fmt::color::cornsilk) | fmt::emphasis::bold, "{}", id_));

    tcp_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::TCP);
    tcp_socket_->Init();

    udp_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::UDP);
    udp_socket_->Init();

    loop_ = new Loop(id_);
    loop_->Start();
}

Loop *Thread::GetLoop()
{
    return loop_;
}