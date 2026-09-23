#include "engine/engine.hpp"

void engine::Engine::Init()
{
    if (_LOGGING)
        fmt::println("{} Engine initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, _NAME));

    for (int i = 0; i < 10; ++i)
    {
        std::thread thread ;

        

        if (thread.joinable())
            thread.join();
    }
}