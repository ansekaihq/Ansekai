#include "engine/net/uring/dispatcher/tcp/tcp.hpp"

/**
 * Usings
 */
using TCP = engine::net::uring::dispatcher::tcp::TCP;
using Uring = engine::net::uring::Uring;

/**
 * Constructor
 */
TCP::TCP(Uring *uring) : Dispatcher(uring)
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