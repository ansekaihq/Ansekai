#include "engine/net/uring/dispatcher/udp/udp.hpp"

/**
 * Usings
 */
using UDP = engine::net::uring::dispatcher::udp::UDP;

/**
 * Constructor
 */
UDP::UDP(struct io_uring *uring) : Dispatcher(uring)
{
}

/**
 * Accept methods
 */
void UDP::Accept()
{
}

/**
 * Recv/Read methods
 * Zero Copy RX
 */
void UDP::ZcRX()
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