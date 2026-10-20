#include "engine/loop/network-loop/network-loop.hpp"

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/thread/thread.hpp"

// Dispatchers
#include "engine/net/uring/dispatcher/tcp/tcp.hpp"
#include "engine/net/uring/dispatcher/udp/udp.hpp"

// Event Loops
#include "engine/loop/event/tcp/tcp-loop.hpp"

/**
 * Usings
 */
using NetworkLoop = engine::loop::network::NetworkLoop;
using Config = config::Config;

// Dispatchers
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using UDP = engine::net::uring::dispatcher::udp::UDP;

// Event Loops
using TcpEventLoop = engine::loop::event::tcp::TcpEventLoop;

using Socket = engine::net::socket::Socket;
using Thread = engine::thread::Thread;

/**
 * Constructor
 */
NetworkLoop::NetworkLoop(Thread &thread) : Loop(thread)
{
}

/**
 * Start Loop Settings
 */
void NetworkLoop::Start()
{
    Loop::Start();

    tcp_dispatcher_ = new TCP(GetUring(), GetThread());
    udp_dispatcher_ = new UDP(GetUring(), GetThread());

    tcp_event_loop_ = new TcpEventLoop(GetUring(), GetThread(), tcp_dispatcher_);

    tcp_dispatcher_->Accept();

    io_uring_submit(GetUring()->GetUring());
}

NetworkLoop::Result NetworkLoop::Tick()
{
    struct io_uring_cqe *cqe;
    int ret = io_uring_wait_cqe(GetUring()->GetUring(), &cqe);
    if (ret < 0)
        return Result::BREAK;

    io_uring_cqe_seen(GetUring()->GetUring(), cqe);

    uint64_t udata = (uint64_t)io_uring_cqe_get_data64(cqe);
    auto box = tcp_dispatcher_->OpFromBox(udata);

    if (box == nullptr)
        return Result::CONTINUE;

    auto iterator = GetThread()->GetConnections()->find(box->GetFileDescriptor());
    // If iterator is valid, take it connection object
    // If iterator is not valid, send null pointer
    // In accept states, iterator will be not valid, and send null pointer, already there's no need connection object in accept states
    auto *conn = (iterator != GetThread()->GetConnections()->end()) ? iterator->second.get() : nullptr;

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