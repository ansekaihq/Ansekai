#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/net/uring/dispatcher/dispatcher.hpp"

namespace engine::net::uring::dispatcher::udp
{
    class UDP : Dispatcher
    {
    public:
        UDP(struct io_uring *uring);

        /**
         * Accept methods
         */
        void Accept() override;

        /**
         * Recv/Read methods
         * Zero Copy RX
         */
        void ZcRX() override;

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
        const std::string_view kName = "[UDP]";
    };
}