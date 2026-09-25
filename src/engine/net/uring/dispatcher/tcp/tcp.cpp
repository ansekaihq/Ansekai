#include "engine/net/uring/dispatcher/tcp/tcp.hpp"

/**
 * Usings
 */
using TCP = engine::net::uring::dispatcher::tcp::TCP;

/**
 * Constructor
 */
TCP::TCP(struct io_uring *uring) : Dispatcher(uring)
{
}

/**
 * Accept methods
 */
void TCP::Accept()
{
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