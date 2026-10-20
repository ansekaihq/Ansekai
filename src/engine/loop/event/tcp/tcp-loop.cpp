#include "engine/loop/event/tcp/tcp-loop.hpp"

/**
 * Usings
 */
using Config = config::Config;

// Event Loops
using TcpEventLoop = engine::loop::event::tcp::TcpEventLoop;

using Loop = engine::loop::Loop;
using Thread = engine::thread::Thread;
using Uring = engine::net::uring::Uring;
using IoOp = engine::net::uring::op::IoOp;
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using Connection = engine::net::connection::Connection;

/**
 * Constructor
 */
TcpEventLoop::TcpEventLoop(Uring *uring, Thread *thread, TCP *tcp_dispatcher) : Event(uring, thread)
{
    tcp_dispatcher_ = tcp_dispatcher;
}

void TcpEventLoop::Start()
{
}

Loop::Result TcpEventLoop::Tick(int res, IoOp *box, bool has_more, bool is_notif, Connection *conn)
{
    switch (box->GetType())
    {
    /**
     * Accept
     */
    case IoOp::Type::ACCEPT:
    {
        int fd = res;
        auto *tmp_conn = tcp_dispatcher_->CreateConnection(fd);
        tcp_dispatcher_->ZcRX(tmp_conn);

        if (!has_more)
            tcp_dispatcher_->Accept();

        io_uring_submit(GetUring()->GetUring());
        break;
    }

    /**
     * Zero Copy RX (Recv/Read)
     */
    case IoOp::Type::ZCRX:
    {
        io_uring_submit(GetUring()->GetUring());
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
            io_uring_submit(GetUring()->GetUring());
            break;
        }

        std::string a = std::string((static_cast<char *>(GetUring()->GetArea()) + (box->GetIDX() * GetUring()->GetBufferSize())), res);
        std::cout << a << std::endl;

        /**
         * Release Buffer Pool IDX
         */
        GetUring()->GetRXPool()->Release(box->GetIDX());

        if (a == "Ping")
            tcp_dispatcher_->ZcTX(conn);

        io_uring_submit(GetUring()->GetUring());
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

        tcp_dispatcher_->ZcRX(conn);
        io_uring_submit(GetUring()->GetUring());
        break;
    }
    }

    return Loop::Result::CONTINUE;
}