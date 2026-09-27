#include "engine/loop/loop.hpp"

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/thread/thread.hpp"
#include "engine/net/uring/dispatcher/tcp/tcp.hpp"
#include "engine/net/uring/dispatcher/udp/udp.hpp"

/**
 * Usings
 */
using Loop = engine::loop::Loop;
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using UDP = engine::net::uring::dispatcher::udp::UDP;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;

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
    uring_ = new Uring();

    tcp_dispatcher_ = new TCP(uring_, thread_);
    udp_dispatcher_ = new UDP(uring_, thread_);

    tcp_dispatcher_->Accept(thread_->GetTCPSocket()->GetFileDescriptor());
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

    int res = cqe->res;

    return Result::CONTINUE;
}

/**
 * Get Thread of this loop
 */
Thread *Loop::GetThread()
{
    return thread_;
}