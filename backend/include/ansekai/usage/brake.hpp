#pragma once

#include "ansekai/usage/usage.hpp"

#include <cstdint>
#include <optional>

// How much use a server may tell of an account. A signature only says who speaks: a server in wrong hands signs whatever it likes for the accounts that have a
// game there. So what it adds has a rate in dollars, and what is above it waits for the admin. Without the database and without a clock, moments are in
// milliseconds since 1970
namespace ansekai::usage::brake
{
    // What is kept beside the numbers of a month that an account used on a server
    struct Mark
    {
        Use most;               // The largest numbers so far, one that tells less and then more again adds nothing twice
        int64_t used_until = 0; // What it added so far fills the rate up to this moment
        int rate = 1;           // How many times the rate the admin allowed
    };

    // The time the numbers are of
    struct Times
    {
        int64_t begin = 0; // The first moment the account could use something there: the month began, or its first game there was made
        int64_t end = 0;   // The month is over
        int64_t heard = 0; // Until when the server told everything before this, 0 when it never did
        int64_t now = 0;
    };

    struct Verdict
    {
        bool takes = false;
        Mark mark;          // What to keep with the numbers when they are taken
        double dollars = 0; // What they add
    };

    // Look at new numbers. A server that was away brings all of it at once, so the time since it was heard counts, and never less than a day
    Verdict look(const std::optional<Mark> &before, const Use &told, const Times &times, double dollars_an_hour);
} // namespace ansekai::usage::brake
