#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/thread/thread.hpp"

namespace engine::thread::runtime
{
    class RuntimeThread : engine::thread::Thread
    {
    public:
        RuntimeThread(int thread_id);

        void Init() override;

        /**
         * Sockets
         * TCP & UDP
         */
        engine::net::socket::Socket *GetIPCSocket();

        /**
         * Get Loop
         */
        engine::loop::Loop *GetLoop() override;

    private:
        const inline static std::string_view kName = "[RUNTIME-THREAD]";

        /**
         * Tcp and Udp Listener Sockets
         */
        engine::net::socket::Socket *ipc_socket_;

        /**
         * Thread main loop
         */
        engine::loop::runtime::RuntimeLoop *loop_;
    };
}