#include "ansekai/core/thread_pool.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <utility>

/**
 * Usings
 */
using Lane = ansekai::core::Lane;
using PoolLimits = ansekai::core::PoolLimits;
using ThreadPool = ansekai::core::ThreadPool;

ThreadPool::ThreadPool(unsigned threads, PoolLimits limits) : limits_(limits)
{
    for (unsigned index = 0; index < threads; index++)
    {
        threads_.emplace_back([this](std::stop_token stop) { work(stop); });
    }
}

ThreadPool::ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit)
    : ThreadPool(threads, PoolLimits{.queue = queue_limit, .lane = lane_limit, .group = 0, .running = 0, .lane_running = 0})
{
}

ThreadPool::~ThreadPool()
{
    threads_.clear();
}

/**
 * Add a job
 */
bool ThreadPool::submit(std::function<void()> job)
{
    return submit(Lane{}, std::move(job));
}

/**
 * Add a job to a lane
 */
bool ThreadPool::submit(const std::string &lane, std::function<void()> job)
{
    return submit(Lane{lane, lane}, std::move(job));
}

/**
 * Add a job to a lane of a group
 */
bool ThreadPool::submit(const Lane &lane, std::function<void()> job)
{
    {
        std::lock_guard lock(mutex_);
        auto waiting = lanes_.find(lane.name);
        auto group = groups_.find(lane.group);
        std::size_t of_lane = waiting == lanes_.end() ? 0 : waiting->second.jobs.size();
        std::size_t of_group = group == groups_.end() ? 0 : group->second.queued;

        if (queued_ >= limits_.queue || (limits_.lane != 0 && !lane.name.empty() && of_lane >= limits_.lane) || (limits_.group != 0 && !lane.group.empty() && of_group >= limits_.group))
        {
            return false;
        }

        auto &jobs = lanes_[lane.name];

        if (jobs.jobs.empty())
        {
            jobs.group = lane.group;
            turns_.push_back(lane.name);
        }

        jobs.jobs.push_back(std::move(job));
        groups_[jobs.group].queued++;
        queued_++;
    }

    ready_.notify_one();

    return true;
}

/**
 * The first lane whose turn it is
 */
std::deque<std::string>::iterator ThreadPool::next_turn()
{
    return std::ranges::find_if(turns_, [this](const std::string &name)
    {
        const std::string &group = lanes_.find(name)->second.group;

        if (limits_.lane_running != 0 && !name.empty())
        {
            if (auto running = running_.find(name); running != running_.end() && running->second >= limits_.lane_running)
            {
                return false;
            }
        }

        return limits_.running == 0 || group.empty() || groups_.find(group)->second.running < limits_.running;
    });
}

/**
 * Forget a group without a job
 */
void ThreadPool::let_go(const std::string &group)
{
    auto found = groups_.find(group);

    if (found != groups_.end() && found->second.queued == 0 && found->second.running == 0)
    {
        groups_.erase(found);
    }
}

/**
 * Run jobs until the pool is destroyed
 */
void ThreadPool::work(std::stop_token stop)
{
    while (true)
    {
        std::function<void()> job;
        std::string group;
        std::string lane;

        {
            std::unique_lock lock(mutex_);

            if (!ready_.wait(lock, stop, [this] { return next_turn() != turns_.end(); }))
            {
                return;
            }

            // The lane gives one job and goes to the back while it has more
            auto turn = next_turn();
            lane = std::move(*turn);

            auto found = lanes_.find(lane);

            turns_.erase(turn);
            group = found->second.group;
            job = std::move(found->second.jobs.front());
            found->second.jobs.pop_front();
            groups_[group].queued--;
            groups_[group].running++;
            queued_--;

            if (limits_.lane_running != 0)
            {
                running_[lane]++;
            }

            if (found->second.jobs.empty())
            {
                lanes_.erase(found);
            }
            else
            {
                turns_.push_back(lane);
            }
        }

        // A job that throws ends only itself, a throw out of the thread would end the whole server
        try
        {
            job();
        }
        catch (const std::exception &error)
        {
            std::cerr << "a job failed: " << error.what() << std::endl;
        }

        // What the job held goes before its place does
        job = nullptr;

        std::lock_guard lock(mutex_);

        // This thread looks for the next job itself, one that waited for this place of the group is found there
        groups_[group].running--;
        let_go(group);

        if (limits_.lane_running != 0 && --running_[lane] == 0)
        {
            running_.erase(lane);
        }
    }
}
