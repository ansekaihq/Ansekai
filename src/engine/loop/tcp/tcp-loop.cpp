#include "engine/loop/tcp/tcp-loop.hpp"

/**
 * Usings
 */
using Config = config::Config;

// Event Loops
using TcpEventLoop = engine::loop::tcp::TcpEventLoop;

using Thread = engine::thread::Thread;
using Uring = engine::net::uring::Uring;

/**
 * Constructor
 */
TcpEventLoop::TcpEventLoop(Uring *uring, Thread *thread)
{
    uring_ = uring;
    thread_ = thread;
}

void TcpEventLoop::Start()
{
}

void TcpEventLoop::Tick()
{
}