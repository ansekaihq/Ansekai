#pragma once

#include "ansekai/core/config.hpp"

#include <string>

// What is done to a database that came out of a copy, on the command line and with the server stopped: `ansekai --after-restore` before the first start, and
// `ansekai --gap` for what only the machine of before has
namespace ansekai::office::restore
{
    // Read what root left in the folder of the restore and make the database one that may start: a main gets its paper, new keys and held charges, a node only
    // says that it came back. One transaction, and a second time does nothing. Prints one line of JSON, 0 when it is done
    int after(const core::Config &config, const std::string &migrations);

    // On the machine of before: print what was made there since the copy. With the file of that on the new main: say what of it is missing here, and take over the
    // accounts, games and lower limits of the lines that are named, nothing else and without a password
    int gap(const core::Config &config, const std::string &file, const std::string &lines);
} // namespace ansekai::office::restore
