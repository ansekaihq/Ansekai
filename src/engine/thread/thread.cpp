#include "engine/thread/thread.hpp"

engine::thread::Thread::Thread(int thread_id) : id_(thread_id) {}

void engine::thread::Thread::Init()
{
    if (_LOGGING)
        fmt::println("{} {} Thread {} initialized successfully.",
                     fmt::format(fg(fmt::color::orange) | fmt::emphasis::faint, "{}", _NAME),
                     fmt::format(fg(fmt::color::light_green) | fmt::emphasis::faint, "[{}]", std::this_thread::get_id()),
                     fmt::format(fg(fmt::color::cornsilk) | fmt::emphasis::bold, "{}", id_));

    loop_ = new engine::loop::Loop();
    loop_->Start();
}

engine::loop::Loop *engine::thread::Thread::GetLoop()
{
    return loop_;
}