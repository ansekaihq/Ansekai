#pragma once

#include "engine/loop/loop.hpp"

#define _NAME           "[THREAD]"
#define _LOGGING        config::Config::is_logging_

namespace engine
{
    namespace thread
    {
        class Thread
        {
        public:
            /**
             * Initialization Thread
             */
            void Init();

            /**
             * Get Loop
             */
            engine::loop::Loop GetLoop();

        private:
            engine::loop::Loop loop_;
        };
    } // namespace thread
} // namespace engine
