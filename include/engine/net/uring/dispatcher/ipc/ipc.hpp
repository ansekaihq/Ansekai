#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/net/uring/dispatcher/dispatcher.hpp"

namespace engine::net::uring::dispatcher::ipc
{
    class IPC : public Dispatcher
    {
    public:
        IPC(engine::net::uring::Uring *uring, engine::thread::Thread *thread);

        /**
         * Accept methods
         */
        void Accept(int fd) override;
        void Accept() override;

        /**
         * Recv/Read methods
         * Zero Copy RX
         */
        void ZcRX(engine::net::connection::Connection *conn) override;

        /**
         * Read Fixed
         * Zero Copy Fallback
         */
        void ReadFixed(engine::net::connection::Connection *conn) override;

        /**
         * Write/Send methods
         * Zero Copy TX
         */
        void ZcTX(engine::net::connection::Connection *conn) override;

    private:
        const inline static std::string_view kName = "[IPC]";
    };
}