#include "ansekai/core/disk.hpp"

/**
 * Get the loop of this thread
 */
tsunagi::Loop &ansekai::core::thread_loop()
{
    thread_local tsunagi::Loop loop({.entries = 64});

    return loop;
}
