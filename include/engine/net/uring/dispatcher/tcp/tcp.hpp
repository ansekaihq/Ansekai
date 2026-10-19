#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/net/uring/dispatcher/dispatcher.hpp"

namespace engine::net::uring::dispatcher::tcp
{
    class TCP : public Dispatcher
    {
    public:
        /**
         * Constructor
         */
        TCP(engine::net::uring::Uring *uring, engine::thread::Thread *thread);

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

        /**
         * Create Connection from FD (In accept step)
         */
        engine::net::connection::Connection *CreateConnection(int fd);

    private:
        const inline static std::string_view kName = "[TCP]";
    };
}