#include "engine/thread/thread.hpp"

/**
 * Usings
 */
using Thread = engine::thread::Thread;
using Loop = engine::loop::Loop;
using Config = config::Config;

/**
 * Constructor
 */
Thread::Thread(int thread_id) : id_(thread_id) {}

void Thread::Init()
{
    if (Config::GetLogging())
        fmt::println("{} {} Thread {} initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, "{}", kName),
                     fmt::format(fg(fmt::color::light_green) | fmt::emphasis::faint, "[{}]", std::this_thread::get_id()),
                     fmt::format(fg(fmt::color::cornsilk) | fmt::emphasis::bold, "{}", id_));

    loop_ = new Loop();
    loop_->Start();
}

Loop *Thread::GetLoop()
{
    return loop_;
}