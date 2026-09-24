#include "engine/engine.hpp"

/**
 * Variables
 */
thread_local engine::thread::Thread *engine::Engine::thread_;

/**
 * Init Engine
 */
void engine::Engine::Init()
{
    if (_LOGGING)
        fmt::println("{} Engine initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, _NAME));

    for (int i = 0; i < config::Config::thread_count_; ++i)
    {
        threads_.push_back(std::thread([this, i]()
                                       { 
                            thread_ = new engine::thread::Thread(i);

                            // Init thread and loop
                            thread_->Init();

                            // Tick loop
                            while (true) {
                                thread_->GetLoop()->Tick();
                            } }));
    }

    for (auto &thread : threads_)
    {
        thread.join();
    }
}