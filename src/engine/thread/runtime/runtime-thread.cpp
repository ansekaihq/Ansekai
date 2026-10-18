#include "engine/thread/runtime/runtime-thread.hpp"

/**
 * Usings
 */
using RuntimeThread = engine::thread::runtime::RuntimeThread;
using Socket = engine::net::socket::Socket;
using Loop = engine::loop::Loop;

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/loop/loop.hpp"

/**
 * Constructor
 */
RuntimeThread::RuntimeThread(int thread_id) : Thread(thread_id)
{
}

void RuntimeThread::Init()
{
    ipc_socket_ = new Socket(Socket::Type::LISTENER, Socket::Mode::TCP);
    ipc_socket_->Init();

    loop_ = new Loop(*this);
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