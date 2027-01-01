#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"

#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

// The log of changes of a main: every change of an account, a plan, a payment or a setting stands in it for seven days, with what was there before. It never
// stands in the way of the change itself, and turns itself off before it does harm
namespace ansekai::office::log
{
    // Where the log is: the number of the office, the last batch and the hash over everything up to it. Empty while the log is off
    struct Head
    {
        int64_t number = 0;
        int64_t batch = 0;
        std::string chain;

        explicit operator bool() const { return !chain.empty(); }
    };

    Head head(db::Database &database);

    // Keep the log on the current thread until the stop: only on a main, on a node there is none
    void run(std::stop_token stop, const core::Config &config);

    // `ansekai --undo`: what a table was before a moment, shown first and put back after a yes. Only on the server itself, no page and no route leads here.
    // The words come after the option, the answer is the exit status of the program
    int undo(db::Database &database, const std::vector<std::string> &words);

    // `ansekai --forget`: everything the log knows of an account that its owner closed goes at once, nothing of it can come back
    int forget(db::Database &database, const std::vector<std::string> &words);
} // namespace ansekai::office::log
