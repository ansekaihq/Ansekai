#include "anteiku/core/disk.hpp"

/**
 * Get the loop of this thread
 */
kagune::Loop &anteiku::core::thread_loop()
{
    thread_local kagune::Loop loop({.entries = 64});

    return loop;
}
