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
Event::Event(Uring *uring, Thread *thread, TCP *tcp_dispatcher)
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
