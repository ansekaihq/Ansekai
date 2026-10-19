#include "engine/loop/loop.hpp"

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/thread/thread.hpp"

// Dispatchers
#include "engine/net/uring/dispatcher/tcp/tcp.hpp"
#include "engine/net/uring/dispatcher/udp/udp.hpp"

// Event Loops
#include "engine/loop/protocols/tcp/tcp-loop.hpp"

/**
 * Usings
 */
using Loop = engine::loop::Loop;
using Config = config::Config;

// Dispatchers
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using UDP = engine::net::uring::dispatcher::udp::UDP;

// Event Loops
using TcpEventLoop = engine::loop::protocols::tcp::TcpEventLoop;

using Socket = engine::net::socket::Socket;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;
using NetworkThread = engine::thread::network::NetworkThread;
using RuntimeThread = engine::thread::runtime::RuntimeThread;

using IoOp = engine::net::uring::op::IoOp;

/**
 * Constructor
 */
Loop::Loop(engine::thread::Thread &thread) : thread_(&thread)
{
}

/**
 * Setup Loop
 */
void Loop::Start()
{
    uring_ = new Uring(thread_);

    tcp_dispatcher_ = new TCP(uring_, thread_);

    if (GetThread()->GetThreadType() == Thread::Type::NETWORK)
        udp_dispatcher_ = new UDP(uring_, thread_);

    tcp_event_loop_ = new TcpEventLoop(uring_, thread_, tcp_dispatcher_);

    if (GetThread()->GetThreadType() == Thread::Type::NETWORK)
        tcp_dispatcher_->Accept();
    else
        tcp_dispatcher_->Accept(((RuntimeThread *)GetThread())->GetIPCSocket()->GetFileDescriptor());

    io_uring_submit(uring_->GetUring());
}

/**
 * Loop (While)
 */
Loop::Result Loop::Tick()
{
    struct io_uring_cqe *cqe;
    int ret = io_uring_wait_cqe(uring_->GetUring(), &cqe);
    if (ret < 0)
        return Result::BREAK;

    io_uring_cqe_seen(uring_->GetUring(), cqe);

    uint64_t udata = (uint64_t)io_uring_cqe_get_data64(cqe);
    auto box = tcp_dispatcher_->OpFromBox(udata);

    if (box == nullptr)
        return Result::CONTINUE;

    auto iterator = thread_->GetConnections()->find(box->GetFileDescriptor());
    // If iterator is valid, take it connection object
    // If iterator is not valid, send null pointer
    // In accept states, iterator will be not valid, and send null pointer, already there's no need connection object in accept states
    auto *conn = (iterator != thread_->GetConnections()->end()) ? iterator->second.get() : nullptr;

    bool has_more = cqe->flags & IORING_CQE_F_MORE;  // Multi Shot is still valid?
    bool is_notif = cqe->flags & IORING_CQE_F_NOTIF; // There are a notify?

    int res = cqe->res;

    /*if (res < 0)
    {
        conn->GetSocket().Close();

        // Error Handling
        return Result::CONTINUE;
    }*/

    switch (box->GetMode())
    {
    case Socket::Mode::TCP:
    {
        return tcp_event_loop_->Tick(res, box, has_more, is_notif, conn);
    }

    case Socket::Mode::UDP:
    {
        break;
    }
    }

    return Result::CONTINUE;
}

/**
 * Get Thread of this loop
 */
Thread *Loop::GetThread()
{
    return thread_;
}