#include "engine/net/uring/uring.hpp"

/**
 * Usings
 */
using Uring = engine::net::uring::Uring;

/**
 * Constructor
 */
Uring::Uring()
{
    
}

/**
 * Get IO Uring
 */
struct io_uring *Uring::GetUring()
{
    if (uring_ == nullptr)
        fmt::println("{} uring_ object is nullptr!",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::faint, "{}", kName));

    return uring_;
}