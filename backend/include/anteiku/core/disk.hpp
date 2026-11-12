#pragma once

#include "kagune/kagune.hpp"
#include "kakuhou/store.hpp"

#include <chrono>
#include <expected>
#include <functional>
#include <optional>

namespace anteiku::core
{
    // Threads of the pool and the ticker have no loop of their own, Kakuhou needs one to reach the disk
    kagune::Loop &thread_loop();

    // Run a call of Kakuhou and wait for its answer on this thread
    template <typename Value>
    std::expected<Value, kakuhou::Error> wait_for(kagune::Loop &loop, const std::function<void(kakuhou::Callback<Value>)> &call)
    {
        std::optional<std::expected<Value, kakuhou::Error>> result;

        call([&result](std::expected<Value, kakuhou::Error> answer) { result.emplace(std::move(answer)); });

        // A post from another loop doesn't keep a loop awake, the timer does
        kagune::Timer keep(loop);

        keep.every(std::chrono::milliseconds(1), [] {});

        while (!result)
        {
            loop.wait();
        }

        return std::move(*result);
    }
} // namespace anteiku::core
