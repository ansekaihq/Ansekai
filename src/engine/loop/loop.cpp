#include "engine/loop/loop.hpp"

/**
 * Usings
 */
using Loop = engine::loop::Loop;
using Uring = engine::net::uring::Uring;

/**
 * Constructor
 */
Loop::Loop(int thread_id) : thread_id_(thread_id)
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