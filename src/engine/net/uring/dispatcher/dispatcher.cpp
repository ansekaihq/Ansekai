#include "engine/net/uring/dispatcher/dispatcher.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Dispatcher = engine::net::uring::dispatcher::Dispatcher;
using Socket = engine::net::socket::Socket;
using IoOp = engine::net::uring::op::IoOp;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;
using Connection = engine::net::connection::Connection;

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
void Dispatcher::Accept(int fd)
{
    if (Config::GetLogging())
        fmt::println("{} Accept Called!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::faint, "{}", kName));
}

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
void Dispatcher::ZcRX(Connection *conn)
{
    if (Config::GetLogging())
        fmt::println("{} Zero Copy RX Called!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::faint, "{}", kName));
}

/**
 * Read Fixed
 * Zero Copy Fallback
 */
void Dispatcher::ReadFixed(Connection *conn)
{
    if (Config::GetLogging())
        fmt::println("{} Read Fixed Called!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::faint, "{}", kName));
}

/**
 * Write/Send methods
 */
void Dispatcher::ZcTX(Connection *conn)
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
 * Into Box and From Box for io uring sqe's
 */
uint64_t Dispatcher::OpIntoBox(int fd, IoOp::Type type, int64_t idx)
{
    auto op = std::make_unique<IoOp>();
    op->SetFileDescriptor(fd);
    op->SetType(type);
    op->SetMode(mode_);
    op->SetIDX(idx);

    uint64_t index = (*thread_->GetIoOpsIndex());

    thread_->GetIoOps()->insert({index, std::move(op)});

    ++(*thread_->GetIoOpsIndex());

    return index;
}

IoOp *Dispatcher::OpFromBox(int box_id)
{
    auto box_iterator = thread_->GetIoOps()->find(box_id);
    if (box_iterator == thread_->GetIoOps()->end())
        return nullptr;

    return box_iterator->second.get();
}

/**
 * Get Thread
 */
Thread *Dispatcher::GetThread()
{
    return thread_;
}

/**
 * Set Dispatcher Type
 */
void Dispatcher::SetMode(Socket::Mode mode)
{
    mode_ = mode;
}

Socket::Mode Dispatcher::GetMode()
{
    return mode_;
}

/**
 * IO Uring
 */
Uring *Dispatcher::GetUring()
{
    return uring_;
}