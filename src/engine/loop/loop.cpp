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
}

/**
 * Get Thread of this loop
 */
Thread *Loop::GetThread()
{
    return thread_;
}

/**
 * Get Uring of this loop
 */
Uring *Loop::GetUring()
{
    return uring_;
}