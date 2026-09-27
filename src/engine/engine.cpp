#include "engine/engine.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Engine = engine::Engine;
using Thread = engine::thread::Thread;
using Loop = engine::loop::Loop;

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
                                Loop::Result res = thread_->GetLoop()->Tick();

                                if(res == Loop::Result::BREAK)
                                    break;

                                if (res == Loop::Result::CONTINUE)
                                    continue;
                            } }));
    }

    for (auto &thread : threads_)
    {
        thread.join();
    }
}