#include "engine/thread/runtime/runtime-thread.hpp"

/**
 * Usings
 */
using RuntimeThread = engine::thread::runtime::RuntimeThread;
using Socket = engine::net::socket::Socket;
using Loop = engine::loop::Loop;
using RuntimeLoop = engine::loop::runtime::RuntimeLoop;
using Config = config::Config;

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/loop/loop.hpp"
#include "engine/loop/runtime-loop/runtime-loop.hpp"

/**
 * Constructor
 */
RuntimeThread::RuntimeThread(int thread_id) : Thread(thread_id)
{
}

void RuntimeThread::Init()
{
    SetThreadType(Type::RUNTIME);

    if (Config::GetLogging())
        fmt::println("{} {} Runtime Thread {} initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, "{}", kName),
                     fmt::format(fg(fmt::color::light_green) | fmt::emphasis::faint, "[{}]", std::this_thread::get_id()),
                     fmt::format(fg(fmt::color::cornsilk) | fmt::emphasis::bold, "{}", GetThreadId()));

    ipc_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::TCP);
    ipc_socket_->Init();

    loop_ = new RuntimeLoop(*this);
    loop_->Start();
}

/**
 * Sockets
 * TCP & UDP
 */
Socket *RuntimeThread::GetIPCSocket()
{
    return ipc_socket_;
}

/**
 * Get Loop
 */
Loop *RuntimeThread::GetLoop()
{
    return loop_;
}