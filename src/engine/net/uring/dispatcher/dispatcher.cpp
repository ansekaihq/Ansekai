#include "engine/net/uring/dispatcher/dispatcher.hpp"

/**
 * Usings
 */
using Dispatcher = engine::net::uring::dispatcher::Dispatcher;

/**
 * Constructor
 */
Dispatcher::Dispatcher(struct io_uring *uring)
{
    uring_ = uring;
}

/**
 * Recv/Read methods
 * Zero Copy RX
 */
void Dispatcher::ZcRX()
{
}

/**
 * Read Fixed
 * Zero Copy Fallback
 */
void Dispatcher::ReadFixed()
{
}

/**
 * Write/Send methods
 */
void Dispatcher::ZcTX()
{
}

/**
 * Create and take Submission Queue Entry (SQE)
 */
struct io_uring_sqe *Dispatcher::GetSqe()
{
    if (!uring_)
        return;

    struct io_uring_sqe *sq = io_uring_get_sqe(uring_);
    if (!sq)
    {
        io_uring_submit(uring_);
        sq = io_uring_get_sqe(uring_);
    }

    if (!sq)
        fmt::println("{} SQ is not valid!",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::faint, "{}", kName));

    return sq;
}