#include "engine/net/uring/dispatcher/tcp/tcp.hpp"

/**
 * Usings
 */
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using Socket = engine::net::socket::Socket;
using IoOp = engine::net::uring::op::IoOp;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;

/**
 * Constructor
 */
TCP::TCP(Uring *uring, Thread *thread) : Dispatcher(uring, thread)
{
    SetMode(Socket::Mode::TCP);
}

/**
 * Accept methods
 */
void TCP::Accept()
{
    io_uring_sqe *sqe = GetSqe();
    if (!sqe)
        return;

    int fd = GetThread()->GetTCPSocket()->GetFileDescriptor();

    // Create User Data
    int udata = OpIntoBox(fd, IoOp::Type::ACCEPT);

    io_uring_prep_multishot_accept(
        sqe,                                              // Submission Queue Entry
        GetThread()->GetTCPSocket()->GetFileDescriptor(), // File Descriptor
        nullptr,                                          // Addr
        nullptr,                                          // Addr Size
        SOCK_NONBLOCK                                     // Flags
    );

    // Submit User Data
    io_uring_sqe_set_data64(sqe, udata);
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