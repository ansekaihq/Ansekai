#include "engine/thread/thread.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Connection = engine::net::connection::Connection;
using Socket = engine::net::socket::Socket;
using IoOp = engine::net::uring::op::IoOp;
using Thread = engine::thread::Thread;

/**
 * Constructor
 */
Thread::Thread(int thread_id) : id_(thread_id) {}

void Thread::Init()
{
    if (Config::GetLogging())
        fmt::println("{} {} Thread {} initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, "{}", kName),
                     fmt::format(fg(fmt::color::light_green) | fmt::emphasis::faint, "[{}]", std::this_thread::get_id()),
                     fmt::format(fg(fmt::color::cornsilk) | fmt::emphasis::bold, "{}", id_));
}

/**
 * Get Last Io Ops Map Index
 */
uint64_t *Thread::GetIoOpsIndex()
{
    return &io_ops_index_;
}

/**
 * Get IO Ops Map
 */
std::unordered_map<int, std::unique_ptr<IoOp>> *Thread::GetIoOps()
{
    return &io_ops_;
}

/**
 * Get Free Io Ops Vector
 */
std::vector<int> *Thread::GetFreeIoOps()
{
    return &free_io_ops_;
}

/**
 * Connections
 */
std::unordered_map<int, std::unique_ptr<Connection>> *Thread::GetConnections()
{
    return &connections_;
}

/**
 * Thread Settings
 */
int Thread::GetThreadId()
{
    return id_;
}