#include "engine/net/uring/uring.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Uring = engine::net::uring::Uring;

/**
 * Constructor
 */
Uring::Uring()
{
    int ret = io_uring_queue_init(Config::GetQueueDepth(), &uring_, 0);

    if (ret < 0)
        fmt::println("{} An error occurred while setting up uring: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::faint, "{}", kName),
                     std::strerror(-ret));
}

/**
 * Get IO Uring
 */
struct io_uring *Uring::GetUring()
{
    if (&uring_ == nullptr)
        fmt::println("{} uring_ object is nullptr!",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::faint, "{}", kName));

    return &uring_;
}