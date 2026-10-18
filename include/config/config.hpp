#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <unistd.h>
#include <thread>

namespace config
{
    class Config
    {
    public:
        /**
         * Functions
         * Set Thread Count
         */
        static void SetConcurrentThreadCount(int thread_count);
        static int GetConcurrentThreadCount();

        /**
         * Set Logging
         */
        static void SetLogging(bool is_logging);
        static bool GetLogging();

        /**
         * Queue Depth For Uring
         */
        static void SetQueueDepth(int queue_depth);
        static int GetQueueDepth();

        /**
         * Port Settings
         */
        static void SetTcpPort(int port);
        static void SetUdpPort(int port);
        static void SetIPCPort(int port);

        static int GetTcpPort();
        static int GetUdpPort();
        static int GetIPCPort();

        /**
         * Zero Copy RX
         */
        static void SetZeroCopyRX(bool zcrx);
        static bool GetZeroCopyRX();

        /**
         * Machine Settings
         */
        static void SetMultiplier(int multiplier);

        static size_t GetRam();
        static int GetMultiplier();

    private:
        const inline static std::string_view kName = "[CONFIG]";

        /**
         * Zero Copy RX is supported or not by NIC Driver
         */
        inline static bool zcrx_ = false;

        /**
         * Program will run on how many threads
         */
        inline static int thread_count_ = -1;
        /**
         * Enable logs or not
         */
        inline static bool is_logging_ = false;

        /**
         * Queue Depth for IO Uring
         */
        inline static int queue_depth_ = -1;

        /**
         * Port Settings
         */
        inline static int udp_port_ = -1;
        inline static int tcp_port_ = -1;
        inline static int ipc_port_ = -1; // This socket will run on TCP

        /**
         * Machine Settings
         */
        inline static size_t ram_ = -1;
        inline static int multiplier_ = -1;
    };
} // namespace config