#include "engine/net/uring/dispatcher/udp/udp.hpp"

/**
 * Usings
 */
using UDP = engine::net::uring::dispatcher::udp::UDP;
using Uring = engine::net::uring::Uring;
using Thread = engine::thread::Thread;

/**
 * Constructor
 */
UDP::UDP(Uring *uring, Thread *thread) : Dispatcher(uring, thread)
{
}

/**
 * Accept methods
 */
void UDP::Accept(int fd)
{
}

/**
 * Recv/Read methods
 * Zero Copy RX
 */
void UDP::ZcRX(int fd)
{
}

/**
 * Read Fixed
 * Zero Copy Fallback
 */
void UDP::ReadFixed()
{
}

/**
 * Write/Send methods
 * Zero Copy TX
 */
void UDP::ZcTX()
{
}