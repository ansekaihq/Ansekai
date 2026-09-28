#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/net/uring/dispatcher/dispatcher.hpp"

namespace engine::net::uring::dispatcher::udp
{
    class UDP : public Dispatcher
    {
    public:
        UDP(engine::net::uring::Uring *uring, engine::thread::Thread *thread);

        /**
         * Accept methods
         */
        void Accept(int fd) override;

        /**
         * Recv/Read methods
         * Zero Copy RX
         */
        void ZcRX(int fd) override;

        /**
         * Read Fixed
         * Zero Copy Fallback
         */
        void ReadFixed() override;

        /**
         * Write/Send methods
         * Zero Copy TX
         */
        void ZcTX() override;

    private:
        const inline static std::string_view kName = "[UDP]";
    };
}