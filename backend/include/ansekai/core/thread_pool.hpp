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
    // Where a job waits: the lane it stands in line in, like one address, and the group the lane is of, like the game that address plays
    struct Lane
    {
        std::string name;
        std::string group;
    };

    // How much of a pool one lane and one group may take, 0 is all of it
    struct PoolLimits
    {
        std::size_t queue = 256;  // Jobs that wait
        std::size_t lane = 0;     // Jobs of one lane that wait
        std::size_t group = 0;    // Jobs of one group that wait, in all of its lanes
        unsigned running = 0;     // Threads one group has at once: slow jobs of one game leave the others to everyone else
        unsigned lane_running = 0; // Threads one lane has at once
    };

    // Threads for the work that would block a network thread.
    // The threads take a job of each lane in turn: a lane with a flood of jobs waits behind its own jobs, not in front of the others
    class ThreadPool
    {
    public:
        // The queue has a limit, so a flood of requests can't grow it forever
        ThreadPool(unsigned threads, PoolLimits limits);
        ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit = 0);

        // Destructor, waits for the running jobs and drops the queued ones
        ~ThreadPool();

        // Add a job, returns false if the queue, its lane or its group is full
        // A job without a lane is of the server itself, it has no limit but the one of the queue; a lane without a group is a group of its own
        bool submit(std::function<void()> job);
        bool submit(const std::string &lane, std::function<void()> job);
        bool submit(const Lane &lane, std::function<void()> job);

    private:
        struct Waiting
        {
            std::string group;
            std::deque<std::function<void()>> jobs;
        };

        struct Group
        {
            std::size_t queued = 0;
            unsigned running = 0;
        };

        // Run jobs until the pool is destroyed
        void work(std::stop_token stop);

        // The first lane in line that has a thread left, in its group too, the lock is held
        std::deque<std::string>::iterator next_turn();

        // A group without a job is forgotten, the lock is held
        void let_go(const std::string &group);

        std::mutex mutex_;
        std::condition_variable_any ready_;
        std::unordered_map<std::string, Waiting> lanes_;
        std::unordered_map<std::string, Group> groups_;
        std::unordered_map<std::string, unsigned> running_; // Jobs of each lane on a thread now, kept only with a limit on them
        std::deque<std::string> turns_; // Each lane that has jobs once, the next job comes from the first that may run
        std::size_t queued_ = 0;
        PoolLimits limits_;
        std::vector<std::jthread> threads_;
    };
} // namespace ansekai::core
