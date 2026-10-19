#include "engine/net/uring/dispatcher/tcp/tcp.hpp"

/**
 * Usings
 */
using Config = config::Config;
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using Connection = engine::net::connection::Connection;
using Socket = engine::net::socket::Socket;
using IoOp = engine::net::uring::op::IoOp;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;
using NetworkThread = engine::thread::network::NetworkThread;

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
void TCP::Accept(int fd)
{
    io_uring_sqe *sqe = GetSqe();
    if (!sqe)
        return;

    // Create User Data
    int udata = OpIntoBox(fd, IoOp::Type::ACCEPT, 0);

    io_uring_prep_multishot_accept(
        sqe,          // Submission Queue Entry
        fd,           // File Descriptor
        nullptr,      // Addr
        nullptr,      // Addr Size
        SOCK_NONBLOCK // Flags
    );

    // Submit User Data
    io_uring_sqe_set_data64(sqe, udata);
}

void TCP::Accept()
{
    io_uring_sqe *sqe = GetSqe();
    if (!sqe)
        return;

    int fd = ((NetworkThread *)GetThread())->GetTCPSocket()->GetFileDescriptor();

    // Create User Data
    int udata = OpIntoBox(fd, IoOp::Type::ACCEPT, 0);

    io_uring_prep_multishot_accept(
        sqe,          // Submission Queue Entry
        fd,           // File Descriptor
        nullptr,      // Addr
        nullptr,      // Addr Size
        SOCK_NONBLOCK // Flags
    );

    // Submit User Data
    io_uring_sqe_set_data64(sqe, udata);
}

/**
 * Recv/Read methods
 * Zero Copy RX
 */
void TCP::ZcRX(Connection *conn)
{
    if (Config::GetZeroCopyRX())
    {
    }
    else
        ReadFixed(conn);
}

/**
 * Read Fixed
 * Zero Copy Fallback
 */
void TCP::ReadFixed(Connection *conn)
{
    io_uring_sqe *sqe = GetSqe();
    if (!sqe)
        return;

    int fd = conn->GetSocket().GetFileDescriptor();
    int idx = GetUring()->GetRXPool()->Acquire();
    int udata = OpIntoBox(fd, IoOp::Type::READ_FIXED, idx);

    io_uring_prep_read_fixed(
        sqe,                                                                                // Submission Queue Entry
        fd,                                                                                 // File Descriptor
        (static_cast<char *>(GetUring()->GetArea()) + (idx * GetUring()->GetBufferSize())), // Area
        GetUring()->GetBufferSize(),                                                        // Size
        0,                                                                                  // Offset
        0                                                                                   // Register Group
    );

    // Submit User Data
    io_uring_sqe_set_data64(sqe, udata);
}

/**
 * Write/Send methods
 * Zero Copy TX
 */
void TCP::ZcTX(Connection *conn)
{
    io_uring_sqe *sqe = GetSqe();
    if (!sqe)
        return;

    int fd = conn->GetSocket().GetFileDescriptor();
    int udata = OpIntoBox(fd, IoOp::Type::ZCTX, 0);

    // Fix
    // Just test response message
    const char *http_response =
        "Pong!";

    io_uring_prep_send_zc(
        sqe,
        fd,
        http_response,
        strlen(http_response),
        0,
        0);

    // Submit User Data
    io_uring_sqe_set_data64(sqe, udata);
}

/**
 * Create Connection from FD (In accept step)
 */
Connection *TCP::CreateConnection(int fd)
{
    auto connection = std::make_unique<Connection>();
    connection->GetSocket().SetFileDescriptor(fd);

    // Insert Connection to map
    GetThread()->GetConnections()->insert({fd, std::move(connection)});

    // Return the added connection as pointer (get())
    return GetThread()->GetConnections()->at(fd).get();
}