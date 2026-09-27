#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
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

        static int GetTcpPort();
        static int GetUdpPort();

        /**
         * Zero Copy RX
         */
        static void SetZeroCopyRX(bool zcrx);
        static bool GetZeroCopyRX();

    private:
        const inline static std::string_view kName = "[CONFIG]";

        /**
         * Zero Copy RX is supported or not by NIC Driver
         */
        static bool zcrx_;

        /**
         * Program will run on how many threads
         */
        static int thread_count_;
        /**
         * Enable logs or not
         */
        static bool is_logging_;

        /**
         * Queue Depth for IO Uring
         */
        static int queue_depth_;

        /**
         * Port Settings
         */
        static int udp_port_;
        static int tcp_port_;
    };
} // namespace config