#include "engine/engine.hpp"

/**
 * Usings
 */
using Engine = engine::Engine;
using Thread = engine::thread::Thread;
using Config = config::Config;

/**
 * Variables
 */
thread_local Thread *Engine::thread_;

/**
 * Init Engine
 */
void Engine::Init()
{
    if (Config::GetLogging())
        fmt::println("{} Engine initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, kName));

    for (int i = 0; i < Config::GetConcurrentThreadCount(); ++i)
    {
        threads_.push_back(std::thread([this, i]()
                                       { 
                            thread_ = new Thread(i);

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