#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ansekai::core
{
    // Threads for the work that would block a network thread.
    // Jobs wait in lanes, like one for each game, and the threads take a job of each lane in turn: a lane with a flood of jobs waits behind its own jobs,
    // not in front of the others
    class ThreadPool
    {
    public:
        // The queue has a limit, so a flood of requests can't grow it forever, and one lane takes at most lane_limit of it, 0 is all of it
        ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit = 0);

        // Destructor, waits for the running jobs and drops the queued ones
        ~ThreadPool();

        // Add a job, returns false if the queue or its lane is full
        bool submit(std::function<void()> job);
        bool submit(const std::string &lane, std::function<void()> job);

    private:
        // Run jobs until the pool is destroyed
        void work(std::stop_token stop);

        std::mutex mutex_;
        std::condition_variable_any ready_;
        std::unordered_map<std::string, std::deque<std::function<void()>>> lanes_;
        std::deque<std::string> turns_; // Each lane that has jobs once, the next job comes from the first
        std::size_t queued_ = 0;
        std::size_t queue_limit_;
        std::size_t lane_limit_;
        std::vector<std::jthread> threads_;
    };
} // namespace ansekai::core
