#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/net/uring/dispatcher/dispatcher.hpp"

namespace engine::net::uring::dispatcher::tcp
{
    class TCP : Dispatcher
    {
    public:
        TCP();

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
    };
}