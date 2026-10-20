#include "engine/net/uring/dispatcher/ipc/ipc.hpp"

/**
 * Usings
 */
using IPC = engine::net::uring::dispatcher::ipc::IPC;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;
using Connection = engine::net::connection::Connection;

/**
 * Constructor
 */
IPC::IPC(Uring *uring, Thread *thread) : Dispatcher(uring, thread)
{
}

/**
 * Accept methods
 */
void IPC::Accept(int fd)
{
}

void IPC::Accept()
{
}

/**
 * Recv/Read methods
 * Zero Copy RX
 */
void IPC::ZcRX(Connection *conn)
{
}

/**
 * Read Fixed
 * Zero Copy Fallback
 */
void IPC::ReadFixed(Connection *conn)
{
}

/**
 * Write/Send methods
 * Zero Copy TX
 */
void IPC::ZcTX(Connection *conn)
{
}