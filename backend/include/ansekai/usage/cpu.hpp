#pragma once

#include <string>

namespace ansekai::usage::cpu
{
    // Counts the CPU time of this thread for one game while it lives
    // A scope inside another one counts nothing, the outer one already counts that time
    class Scope
    {
    public:
        // The game can be empty and come later with charge()
        explicit Scope(const std::string &game = {});

        // Destructor
        ~Scope();

        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

    private:
        bool outer_;
        long long start_ = 0;
    };

    // Time that this thread really ran since it started, in microseconds
    long long thread_micros();

    // Name the game of the scope that runs on this thread, for work that learns its game late
    void charge(const std::string &game);

    // The CPU time of a game in the last whole second, 100 is one core and many threads together can pass it
    double percent(const std::string &game);
} // namespace ansekai::usage::cpu
