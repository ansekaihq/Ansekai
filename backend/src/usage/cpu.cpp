#include "anteiku/usage/cpu.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <mutex>
#include <unordered_map>

/**
 * Usings
 */
using anteiku::usage::cpu::Scope;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::seconds kWindow(1);

namespace
{
    // The scope that runs on this thread now, one at a time
    struct Running
    {
        bool active = false;
        std::string game;
    };

    struct Window
    {
        Clock::time_point start = Clock::now();
        long long micros = 0;
        long long last = 0; // Of the second before
    };

    thread_local Running running;

    std::mutex mutex;
    std::unordered_map<std::string, Window> windows;

    void roll(Window &window)
    {
        if (Clock::now() - window.start >= kWindow)
        {
            // A second without any work in between was quiet
            window.last = Clock::now() - window.start < 2 * kWindow ? window.micros : 0;
            window.start = Clock::now();
            window.micros = 0;
        }
    }

    void add(const std::string &game, long long micros)
    {
        std::scoped_lock lock(mutex);
        Window &window = windows[game];

        roll(window);
        window.micros += micros;
    }
} // namespace

/**
 * Time that this thread really ran
 */
long long anteiku::usage::cpu::thread_micros()
{
    // Waiting for the database or the disk isn't in it
    timespec now{};

    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);

    return static_cast<long long>(now.tv_sec) * 1000000 + now.tv_nsec / 1000;
}

/**
 * Start counting
 */
Scope::Scope(const std::string &game) : outer_(!running.active)
{
    if (!outer_)
    {
        charge(game);
        return;
    }

    running.active = true;
    running.game = game;
    start_ = anteiku::usage::cpu::thread_micros();
}

/**
 * Stop counting and give the time to the game
 */
Scope::~Scope()
{
    if (!outer_)
    {
        return;
    }

    if (!running.game.empty())
    {
        add(running.game, anteiku::usage::cpu::thread_micros() - start_);
    }

    running.active = false;
    running.game.clear();
}

/**
 * Name the game of the scope that runs on this thread
 */
void anteiku::usage::cpu::charge(const std::string &game)
{
    if (running.active && running.game.empty())
    {
        running.game = game;
    }
}

/**
 * The CPU time of a game in the last whole second
 */
double anteiku::usage::cpu::percent(const std::string &game)
{
    std::scoped_lock lock(mutex);
    auto found = windows.find(game);

    if (found == windows.end())
    {
        return 0;
    }

    Window &window = found->second;

    roll(window);

    // A sliding second: the part of the second before that is still in it, and this second so far
    double gone = std::chrono::duration<double>(Clock::now() - window.start) / kWindow;
    double micros = static_cast<double>(window.last) * std::max(1.0 - gone, 0.0) + static_cast<double>(window.micros);

    return micros / 10000.0;
}
