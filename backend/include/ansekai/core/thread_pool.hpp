#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace ansekai::core
{
    // Threads for the work that would block a network thread
    class ThreadPool
    {
    public:
        // The queue has a limit, so a flood of requests can't grow it forever
        ThreadPool(unsigned threads, std::size_t queue_limit);

        // Destructor, waits for the running jobs and drops the queued ones
        ~ThreadPool();

        // Add a job, returns false if the queue is full
        bool submit(std::function<void()> job);

    private:
        // Run jobs until the pool is destroyed
        void work(std::stop_token stop);

        std::mutex mutex_;
        std::condition_variable_any ready_;
        std::deque<std::function<void()>> jobs_;
        std::size_t queue_limit_;
        std::vector<std::jthread> threads_;
    };
} // namespace ansekai::core
