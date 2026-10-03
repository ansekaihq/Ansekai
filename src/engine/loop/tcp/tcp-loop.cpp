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

Loop::Result TcpEventLoop::Tick(int res, IoOp *box, bool has_more, bool is_notif)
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

        if (!has_more)
            tcp_dispatcher_->Accept();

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
        /**
         * If the value returned is 0, it means the connection has been closed. We close the connection.
         */
        if (res == 0)
        {
            /**
             * Also we need delete from connection list
             * Fix
             */
            close(box->GetFileDescriptor());
            io_uring_submit(uring_->GetUring());
            break;
        }

        // (static_cast<char *>(uring_->GetArea()) + (box->GetIDX() * uring_->GetBufferSize()))

        /**
         * Release Buffer Pool IDX
         */
        uring_->GetRXPool()->Release(box->GetIDX());

        auto iterator = thread_->GetConnections()->find(box->GetFileDescriptor());
        if (iterator == thread_->GetConnections()->end())
            break;

        auto *conn = iterator->second.get();

        tcp_dispatcher_->ZcTX(conn);

        io_uring_submit(uring_->GetUring());
        break;
    }

    /**
     * Zero Copy TX (Send/Write)
     */
    case IoOp::Type::ZCTX:
    {
        /**
         * If a notif has been received, the lock on the buffer in RAM has been released, so we need to clear it
         * If a notif has been received, do not process
         */
        if (is_notif)
            break;

        auto iterator = thread_->GetConnections()->find(box->GetFileDescriptor());
        if (iterator == thread_->GetConnections()->end())
            break;

        auto *conn = iterator->second.get();

        tcp_dispatcher_->ZcRX(conn);
        io_uring_submit(uring_->GetUring());
        break;
    }
    }

    return Loop::Result::CONTINUE;
}