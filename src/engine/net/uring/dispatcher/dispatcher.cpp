#include "engine/net/uring/dispatcher/dispatcher.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Dispatcher = engine::net::uring::dispatcher::Dispatcher;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;

/**
 * Constructor
 */
Dispatcher::Dispatcher(Uring *uring, Thread *thread)
{
    uring_ = uring;
    thread_ = thread;
}

/**
 * Accept methods
 */
void Dispatcher::Accept()
{
    if (Config::GetLogging())
        fmt::println("{} Accept Called!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::faint, "{}", kName));
}

/**
 * Recv/Read methods
 * Zero Copy RX
 */
void Dispatcher::ZcRX()
{
    if (Config::GetLogging())
        fmt::println("{} Zero Copy RX Called!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::faint, "{}", kName));
}

/**
 * Read Fixed
 * Zero Copy Fallback
 */
void Dispatcher::ReadFixed()
{
    if (Config::GetLogging())
        fmt::println("{} Read Fixed Called!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::faint, "{}", kName));
}

/**
 * Write/Send methods
 */
void Dispatcher::ZcTX()
{
    if (Config::GetLogging())
        fmt::println("{} Zero Copy TX Called!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::faint, "{}", kName));
}

/**
 * Create and take Submission Queue Entry (SQE)
 */
struct io_uring_sqe *Dispatcher::GetSqe()
{
    if (!uring_)
        return nullptr;

    struct io_uring_sqe *sq = io_uring_get_sqe(uring_->GetUring());
    if (!sq)
    {
        io_uring_submit(uring_->GetUring());
        sq = io_uring_get_sqe(uring_->GetUring());
    }

    if (!sq)
        fmt::println("{} SQ is not valid!",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));

    return sq;
}

/**
 * Get Thread
 */
Thread *Dispatcher::GetThread()
{
    return thread_;
}