#include "engine/loop/loop.hpp"

/**
 * Internal Anteiku modules (Prevention Infinite Loop)
 */
#include "engine/thread/thread.hpp"

/**
 * Usings
 */
using Loop = engine::loop::Loop;
using Thread = engine::thread::Thread;
using Uring = engine::net::uring::Uring;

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
}

/**
 * Loop (While)
 */
void Loop::Tick()
{
}

/**
 * Get Thread of this loop
 */
Thread *Loop::GetThread()
{
    return thread_;
}