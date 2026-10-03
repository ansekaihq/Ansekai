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
using Connection = engine::net::connection::Connection;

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
    /**
     * Accept
     */
    case IoOp::Type::ACCEPT:
    {
        int fd = res;
        auto *conn = tcp_dispatcher_->CreateConnection(fd);
        tcp_dispatcher_->ZcRX(conn);
        
        io_uring_submit(uring_->GetUring());
        break;
    }

    /**
     * Zero Copy RX (Recv/Read)
     */
    case IoOp::Type::ZCRX:
    {
        io_uring_submit(uring_->GetUring());
        break;
    }

    /**
     * Read Fixed
     * Zero Copy Fallback
     */
    case IoOp::Type::READ_FIXED:
    {
        std::cout << (static_cast<char*>(uring_->GetArea()) + (box->GetIDX() * uring_->GetBufferSize())) << std::endl;
        
        io_uring_submit(uring_->GetUring());
        break;
    }

    /**
     * Zero Copy TX (Send/Write)
     */
    case IoOp::Type::ZCTX:
    {
        io_uring_submit(uring_->GetUring());
        break;
    }
    }

    return Loop::Result::CONTINUE;
}