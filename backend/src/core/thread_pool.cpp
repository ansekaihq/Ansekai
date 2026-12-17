#include "ansekai/core/thread_pool.hpp"

#include <exception>
#include <iostream>
#include <utility>

/**
 * Usings
 */
using ThreadPool = ansekai::core::ThreadPool;

ThreadPool::ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit)
    : queue_limit_(queue_limit), lane_limit_(lane_limit == 0 ? queue_limit : lane_limit)
{
    for (unsigned index = 0; index < threads; index++)
    {
        threads_.emplace_back([this](std::stop_token stop) { work(stop); });
    }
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
    return submit("", std::move(job));
}

/**
 * Add a job to a lane
 */
bool ThreadPool::submit(const std::string &lane, std::function<void()> job)
{
    {
        std::lock_guard lock(mutex_);
        auto &jobs = lanes_[lane];

        if (queued_ >= queue_limit_ || jobs.size() >= lane_limit_)
        {
            if (jobs.empty())
            {
                lanes_.erase(lane);
            }

            return false;
        }

        if (jobs.empty())
        {
            turns_.push_back(lane);
        }

        jobs.push_back(std::move(job));
        queued_++;
    }

    ready_.notify_one();

    return true;
}

/**
 * Run jobs until the pool is destroyed
 */
void ThreadPool::work(std::stop_token stop)
{
    while (true)
    {
        std::function<void()> job;

        {
            std::unique_lock lock(mutex_);

            if (!ready_.wait(lock, stop, [this] { return queued_ > 0; }))
            {
                return;
            }

            // The first lane gives one job and goes to the back while it has more
            std::string lane = std::move(turns_.front());
            auto found = lanes_.find(lane);

            turns_.pop_front();
            job = std::move(found->second.front());
            found->second.pop_front();
            queued_--;

            if (found->second.empty())
            {
                lanes_.erase(found);
            }
            else
            {
                turns_.push_back(std::move(lane));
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
    }
}
