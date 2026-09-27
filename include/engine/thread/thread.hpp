#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>
#include <fmt/std.h>
#include <unordered_map>

/**
 * Internal Anteiku modules
 */
#include "config/config.hpp"
#include "engine/loop/loop.hpp"
#include "engine/net/socket/socket.hpp"
#include "engine/net/uring/op/op.hpp"

namespace engine::thread
{
    class Thread
    {
    public:
        /**
         * Constructor
         */
        Thread(int thread_id);

        /**
         * Initialization Thread
         */
        void Init();

        /**
         * Get Loop
         */
        engine::loop::Loop *GetLoop();

        /**
         * Get IO Ops
         */
        uint64_t *GetIoOpsIndex();
        std::unordered_map<int, std::unique_ptr<engine::net::uring::op::IoOp>> *GetIoOps();
        std::vector<int> *GetFreeIoOps();

        /**
         * Sockets
         * TCP & UDP
         */
        engine::net::socket::Socket *GetTCPSocket();
        engine::net::socket::Socket *GetUDPSocket();

    private:
        const inline static std::string_view kName = "[THREAD]";

        /**
         * IoOp Map
         */
        uint64_t io_ops_index_ = 0;
        std::unordered_map<int, std::unique_ptr<engine::net::uring::op::IoOp>> io_ops_;
        std::vector<int> free_io_ops_;

        /**
         * Thread main loop
         */
        engine::loop::Loop *loop_;

        /**
         * Thread settings
         * Thread ID
         */
        int id_ = 0;

        /**
         * Tcp and Udp Listener Sockets
         */
        engine::net::socket::Socket *tcp_socket_;
        engine::net::socket::Socket *udp_socket_;
    };
}