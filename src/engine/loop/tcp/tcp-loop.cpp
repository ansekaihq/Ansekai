#include "engine/loop/tcp/tcp-loop.hpp"

/**
 * Usings
 */
using Config = config::Config;

// Event Loops
using TcpEventLoop = engine::loop::tcp::TcpEventLoop;

using Loop = engine::loop::Loop;
using Thread = engine::thread::Thread;
using Uring = engine::net::uring::Uring;
using IoOp = engine::net::uring::op::IoOp;
using TCP = engine::net::uring::dispatcher::tcp::TCP;

/**
 * Constructor
 */
TcpEventLoop::TcpEventLoop(Uring *uring, Thread *thread, TCP *tcp_dispatcher)
{
    uring_ = uring;
    thread_ = thread;

    tcp_dispatcher_ = tcp_dispatcher;
}

void TcpEventLoop::Start()
{
}

Loop::Result TcpEventLoop::Tick(int res, IoOp *box)
{
    switch (box->GetType())
    {
    case IoOp::Type::ACCEPT:
    {
        int fd = res;
        auto *conn = tcp_dispatcher_->CreateConnection(fd);
        break;
    }

    case IoOp::Type::ZCRX:
    {
        break;
    }

    case IoOp::Type::READ_FIXED:
    {
        break;
    }

    case IoOp::Type::ZCTX:
    {
        break;
    }
    }

    return Loop::Result::CONTINUE;
}