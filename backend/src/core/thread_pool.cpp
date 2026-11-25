#include "ansekai/core/thread_pool.hpp"

#include <exception>
#include <iostream>
#include <utility>

/**
 * Usings
 */
using ThreadPool = ansekai::core::ThreadPool;

ThreadPool::ThreadPool(unsigned threads, std::size_t queue_limit) : queue_limit_(queue_limit)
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
    {
        std::lock_guard lock(mutex_);

        if (jobs_.size() >= queue_limit_)
        {
            return false;
        }

        jobs_.push_back(std::move(job));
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

            if (!ready_.wait(lock, stop, [this] { return !jobs_.empty(); }))
            {
                return;
            }

            job = std::move(jobs_.front());
            jobs_.pop_front();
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
