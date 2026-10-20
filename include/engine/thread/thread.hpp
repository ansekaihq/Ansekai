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
#include "engine/net/connection/connection.hpp"
#include "engine/net/socket/socket.hpp"
#include "engine/net/uring/op/op.hpp"

namespace engine::loop
{
    namespace runtime
    {
        class RuntimeLoop;
    } // namespace runtime

    namespace network
    {
        class NetworkLoop;
    } // namespace network

    class Loop;
}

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
         * Thread Type
         */
        enum class Type
        {
            RUNTIME = 0,
            NETWORK = 1
        };

        /**
         * Initialization Thread
         */
        virtual void Init() = 0;

        /**
         * Get Loop
         */
        virtual engine::loop::Loop *GetLoop() = 0;

        /**
         * Get IO Ops
         */
        uint64_t *GetIoOpsIndex();
        std::unordered_map<int, std::unique_ptr<engine::net::uring::op::IoOp>> *GetIoOps();
        std::vector<int> *GetFreeIoOps();

        /**
         * Connections
         */
        std::unordered_map<int, std::unique_ptr<engine::net::connection::Connection>> *GetConnections();

        /**
         * Thread Settings
         */
        int GetThreadId();

        /**
         * Set Thread Type
         */
        void SetThreadType(Type type);

        /**
         * Get Thread Type
         */
        Type GetThreadType();

    private:
        const inline static std::string_view kName = "[THREAD]";

        /**
         * IoOp Settings
         * io_ops_ (int unique number, IoOp object)
         * free_io_ops_ (int unique number)
         * Never remove deleted object from io_ops_, just add id to free_io_ops_
         * io_ops_index_ last index, an just incremental
         */
        uint64_t io_ops_index_ = 0;
        std::unordered_map<int, std::unique_ptr<engine::net::uring::op::IoOp>> io_ops_;
        std::vector<int> free_io_ops_;

        /**
         * Connections Map
         * FD -> Connection
         */
        std::unordered_map<int, std::unique_ptr<engine::net::connection::Connection>> connections_;

        /**
         * Thread settings
         * Thread ID
         */
        int id_ = 0;

        /**
         * Thread Type
         */
        Type type_;
    };
}