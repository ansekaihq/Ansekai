#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace ansekai::core
{
    // Time of shared threads that each key, like a game, may take in a second. Who took more waits until it is paid back.
    // Waiting counts like work here: a thread that waits for the database is a thread nobody else has
    class Allowance
    {
    public:
        using Clock = std::chrono::steady_clock;

        // Is there time left for this key at so many microseconds a second. A step that had no turn for a while has twice the line: a quiet one of
        // a key gets its turn next to the busy ones, all together still take no more in the long run
        bool left(const std::string &key, int64_t a_second, bool waited = false, Clock::time_point now = Clock::now());

        // A step of this key took a thread for this long
        void spend(const std::string &key, int64_t micros);

    private:
        struct Account
        {
            int64_t taken = 0; // Not paid back yet
            Clock::time_point at;
        };

        std::mutex mutex_;
        std::unordered_map<std::string, Account> accounts_;
        Clock::time_point swept_ = Clock::now();
    };
} // namespace ansekai::core
