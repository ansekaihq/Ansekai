#pragma once

#define _NAME           "[LOOP]"
#define _LOGGING        config::Config::is_logging_

namespace engine
{
    namespace loop
    {
        class Loop
        {
        public:
            void Start();
            void Tick();
        };
    } // namespace loop
} // namespace engine
