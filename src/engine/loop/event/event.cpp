#include "engine/loop/event/event.hpp"

/**
 * Usings
 */
using Config = config::Config;

// Event Loops
using Event = engine::loop::event::Event;

using Loop = engine::loop::Loop;
using Thread = engine::thread::Thread;
using Uring = engine::net::uring::Uring;
using IoOp = engine::net::uring::op::IoOp;
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using Connection = engine::net::connection::Connection;

/**
 * Constructor
 */
Event::Event(Uring *uring, Thread *thread)
{
    uring_ = uring;
    thread_ = thread;
}

/**
 * Event Loop Settings (Initialization)
 */
void Event::Start()
{
}

/**
 * Event Loop (While)
 */
Loop::Result Event::Tick(int res, IoOp *box, bool has_more, bool is_notif, Connection *conn)
{
}

/**
 * Get Uring
 */
Uring *Event::GetUring()
{
    return uring_;
}

/**
 * Get Thread
 */
Thread *Event::GetThread()
{
    return thread_;
}