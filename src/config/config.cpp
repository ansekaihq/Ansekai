#include "config/config.hpp"

/**
 * Variable Initialization
 */
int config::Config::thread_count_;
bool config::Config::is_logging_;

/**
 * Set Thread Count
 */
void config::Config::SetConcurrentThreadCount(int thread_count)
{
    /**
     * If thread count sends zero, get machine thread count
     */
    if (thread_count == 0)
        thread_count_ = std::thread::hardware_concurrency();
    else
        thread_count_ = thread_count;
}

/**
 * Get Thread Count
 */
int config::Config::GetConcurrentThreadCount()
{
    return thread_count_;
}

/**
 * Set Logging
 */
void config::Config::SetLogging(bool is_logging)
{
    is_logging_ = is_logging;
}

/**
 * Get Logging
 */
bool config::Config::GetLogging()
{
    return is_logging_;
}