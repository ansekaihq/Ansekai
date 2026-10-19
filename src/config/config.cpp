#include "config/config.hpp"

/**
 * Usings
 */
using Config = config::Config;

// =============================
// ========== THREAD ===========
// =============================

/**
 * Set Thread Count
 */
void Config::SetConcurrentThreadCount(int thread_count)
{
    /**
     * If thread count sends zero, get machine thread count
     */
    if (thread_count <= 0)
        thread_count_ = std::thread::hardware_concurrency();
    else
        thread_count_ = thread_count;
}

/**
 * Get Thread Count
 */
int Config::GetConcurrentThreadCount()
{
    if (thread_count_ < 2)
        return 2;

    return thread_count_;
}

// =============================
// ========== LOGGING ==========
// =============================

/**
 * Set Logging
 */
void Config::SetLogging(bool is_logging)
{
    is_logging_ = is_logging;
}

/**
 * Get Logging
 */
bool Config::GetLogging()
{
    return is_logging_;
}

// =============================
// ======== QUEUE DEPTH ========
// =============================

/**
 * Set Queue Depth
 */
void Config::SetQueueDepth(int queue_depth)
{
    if (queue_depth <= 0)
        queue_depth = 4096;

    queue_depth_ = queue_depth;
}

/**
 * Get Queue Depth
 */
int Config::GetQueueDepth()
{
    if (queue_depth_ <= 0)
        return 4096;

    return queue_depth_;
}

// =============================
// ======= PORT SETTINGS =======
// =============================

// IPC will run on port 13343 as default
// In firewall, port 13343 should be deny status
// UDP and TCP sockets will run on port 13342 as default

/**
 * Set
 */
void Config::SetTcpPort(int port)
{
    tcp_port_ = port;

    if (tcp_port_ == 0)
        tcp_port_ = 13342;
}

void Config::SetUdpPort(int port)
{
    udp_port_ = port;

    if (udp_port_ == 0)
        udp_port_ = 13342;
}

void Config::SetIPCPort(int port)
{
    ipc_port_ = port;

    if (ipc_port_ == 0)
        ipc_port_ = 13343;
}

/**
 * Get
 */
int Config::GetTcpPort()
{
    if (tcp_port_ <= 0)
        return 13342;

    return tcp_port_;
}

int Config::GetUdpPort()
{
    if (udp_port_ <= 0)
        return 13342;

    return udp_port_;
}

int Config::GetIPCPort()
{
    if (ipc_port_ <= 0)
        return 13343;

    return ipc_port_;
}

/**
 * Zero Copy RX
 */
void Config::SetZeroCopyRX(bool zcrx)
{
    zcrx_ = zcrx;
}

bool Config::GetZeroCopyRX()
{
    return zcrx_;
}

// ==============================
// ====== MACHINE SETTINGS ======
// ==============================
void Config::SetMultiplier(int multiplier)
{
    multiplier_ = multiplier;
}

int Config::GetMultiplier()
{
    if (multiplier_ <= 0)
        return 1;

    return multiplier_;
}

size_t Config::GetRam()
{
    if (ram_ == -1)
        ram_ = sysconf(_SC_PAGESIZE) * sysconf(_SC_PHYS_PAGES);

    return ram_;
}