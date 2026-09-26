#include "engine/thread/thread.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Loop = engine::loop::Loop;
using Thread = engine::thread::Thread;
using Socket = engine::net::socket::Socket;
using IoOp = engine::net::uring::op::IoOp;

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

    loop_ = new Loop(*this);
    loop_->Start();
}

Loop *Thread::GetLoop()
{
    return loop_;
}

/**
 * Get IO Ops Map
 */
std::unordered_map<int, IoOp> *Thread::GetIoOps()
{
    return &io_ops_;
}