#pragma once

#include <chrono>

namespace ansekai::plugins::physics
{
    // The time of a step. A step has no end of its own: thousands of bodies in one place all touch each other. Jolt and Box2D ask for every pair,
    // Jolt for every contact too, once the time is over the answer is that they don't touch and the step ends soon after
    class StepTime
    {
    public:
        using Clock = std::chrono::steady_clock;

        void start(Clock::time_point end)
        {
            end_ = end;
            asked_ = 0;
            over_ = false;
        }

        bool over() const
        {
            return over_;
        }

        // The clock is read now and then only
        bool ask() const
        {
            if (!over_ && (++asked_ & 63) == 0)
            {
                over_ = Clock::now() > end_;
            }

            return over_;
        }

    private:
        Clock::time_point end_ = Clock::time_point::max();
        mutable unsigned asked_ = 0;
        mutable bool over_ = false;
    };
} // namespace ansekai::plugins::physics
