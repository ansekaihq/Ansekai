#include "engine/net/uring/dispatcher/tcp/tcp.hpp"

/**
 * Usings
 */
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;

/**
 * Constructor
 */
TCP::TCP(Uring *uring, Thread *thread) : Dispatcher(uring, thread)
{
}

/**
 * Accept methods
 */
void TCP::Accept()
{
    io_uring_sqe *sqe = GetSqe();
    if (!sqe)
        return;

    io_uring_prep_multishot_accept(
        sqe,                                              // Submission Queue Entry
        GetThread()->GetTCPSocket()->GetFileDescriptor(), // File Descriptor
        nullptr,                                          // Addr
        nullptr,                                          // Addr Size
        SOCK_NONBLOCK                                     // Flags
    );
}

/**
 * Recv/Read methods
 * Zero Copy RX
 */
void TCP::ZcRX()
{
}

/**
 * Read Fixed
 * Zero Copy Fallback
 */
void TCP::ReadFixed()
{
}

/**
 * Write/Send methods
 * Zero Copy TX
 */
void TCP::ZcTX()
{
}