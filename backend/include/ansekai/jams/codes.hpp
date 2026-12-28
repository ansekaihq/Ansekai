#pragma once

#include <string>

// The small things the parts of the jams share
namespace ansekai::jams
{
    // A new code for a jam, twelve signs that nobody mixes up
    std::string new_code();

    // The same with a dash after every fourth sign
    std::string written(const std::string &code);

    // Is this the code, however somebody typed it
    bool same_code(const std::string &code, const std::string &typed);

    // Small letters, digits and dashes inside, 2 to 40 of them
    bool valid_slug(const std::string &slug);

    // Settle every account on the thread of run, right away but not here
    void settle_soon();
} // namespace ansekai::jams
