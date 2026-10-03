#include "engine/net/uring/op/op.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Socket = engine::net::socket::Socket;
using IoOp = engine::net::uring::op::IoOp;

/**
 * Get & Set File Descriptor
 */
void IoOp::SetFileDescriptor(int fd)
{
    fd_ = fd;
}

int IoOp::GetFileDescriptor()
{
    return fd_;
}

/**
 * Get & Set Type
 */
void IoOp::SetType(IoOp::Type type)
{
    type_ = type;
}

IoOp::Type IoOp::GetType()
{
    return type_;
}

/**
 * Get & Set Socket Mode
 */
void IoOp::SetMode(Socket::Mode mode)
{
    mode_ = mode;
}

Socket::Mode IoOp::GetMode()
{
    return mode_;
}

/**
 * Pool IDX
 */
void IoOp::SetIDX(int64_t idx)
{
    if (idx < 0)
        return;

    idx_ = idx;
}

int64_t IoOp::GetIDX()
{
    return idx_;
}