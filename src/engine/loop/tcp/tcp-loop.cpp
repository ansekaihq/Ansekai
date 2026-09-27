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

Loop::Result TcpEventLoop::Tick(int res, IoOp *box)
{
    switch (box->GetType())
    {
    case IoOp::Type::ACCEPT:
    {
        int fd = res;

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