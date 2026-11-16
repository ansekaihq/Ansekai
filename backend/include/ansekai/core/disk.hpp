#pragma once

#include "tsunagi/tsunagi.hpp"
#include "kura/store.hpp"

#include <chrono>
#include <expected>
#include <functional>
#include <optional>

namespace ansekai::core
{
    // Threads of the pool and the ticker have no loop of their own, Kura needs one to reach the disk
    tsunagi::Loop &thread_loop();

    // Run a call of Kura and wait for its answer on this thread
    template <typename Value>
    std::expected<Value, kura::Error> wait_for(tsunagi::Loop &loop, const std::function<void(kura::Callback<Value>)> &call)
    {
        std::optional<std::expected<Value, kura::Error>> result;

        call([&result](std::expected<Value, kura::Error> answer) { result.emplace(std::move(answer)); });

        // A post from another loop doesn't keep a loop awake, the timer does
        tsunagi::Timer keep(loop);

        keep.every(std::chrono::milliseconds(1), [] {});

        while (!result)
        {
            loop.wait();
        }

        return std::move(*result);
    }
} // namespace ansekai::core
