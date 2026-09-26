#include "engine/loop/loop.hpp"

/**
 * Usings
 */
using Loop = engine::loop::Loop;
using Uring = engine::net::uring::Uring;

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