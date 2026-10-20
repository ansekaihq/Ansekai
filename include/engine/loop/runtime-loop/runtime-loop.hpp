#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/loop/loop.hpp"

namespace engine::loop::runtime
{
    class RuntimeLoop : public Loop
    {
    public:
        RuntimeLoop(engine::thread::Thread &thread);

        /**
         * Start Loop Settings
         */
        void Start() override;

        /**
         * Loop (While)
         */
        Result Tick() override;

    private:
        /**
         * Dispatchers
         */
        engine::net::uring::dispatcher::ipc::IPC *ipc_dispatcher_;
    };
}