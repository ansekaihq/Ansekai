#include "ansekai/core/allowance.hpp"

#include <algorithm>

/**
 * Usings
 */
using Allowance = ansekai::core::Allowance;

/**
 * Constants
 */
constexpr int kMostOwed = 3;                     // Seconds of its time, one very slow step doesn't stop a game for long
constexpr std::chrono::minutes kForgetAfter(1);

/**
 * Is there time left
 */
bool Allowance::left(const std::string &key, int64_t a_second, bool waited, Clock::time_point now)
{
    std::scoped_lock lock(mutex_);

    if (now - swept_ > kForgetAfter)
    {
        std::erase_if(accounts_, [now](const auto &entry) { return now - entry.second.at > kForgetAfter; });
        swept_ = now;
    }

    Account &account = accounts_.try_emplace(key, Account{0, now}).first->second;
    auto passed = std::chrono::duration<double>(now - account.at).count();

    account.taken = std::clamp<int64_t>(account.taken - static_cast<int64_t>(passed * static_cast<double>(a_second)), 0, kMostOwed * a_second);
    account.at = now;

    return account.taken < (waited ? 2 * a_second : a_second);
}

/**
 * Count a step
 */
void Allowance::spend(const std::string &key, int64_t micros)
{
    std::scoped_lock lock(mutex_);

    if (auto found = accounts_.find(key); found != accounts_.end())
    {
        found->second.taken += micros;
    }
}
