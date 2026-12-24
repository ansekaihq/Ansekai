#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Code of games runs inside the server, so a fault that some code brings out ends the server for everyone. A loop comes back with the start and would
// bring it out again. So a process that dies writes down whose code ran on the thread that died, and code the server died with twice in a day doesn't
// run again until it changes or the server does
namespace ansekai::core::crashes
{
    // Read what the processes before this one wrote and get ready to write, the build says which server it was.
    // Gives the games whose code ran when a process died since the last start
    std::vector<std::string> watch(const std::string &path, const std::string &build);

    // The code of a game by its bytes
    uint64_t name_of(std::string_view bytecode);

    // The server died with this code before, twice in a day
    bool blamed(uint64_t code);

    // This code runs on this thread while it lives
    class Running
    {
    public:
        Running(uint64_t code, const std::string &game);

        // Destructor
        ~Running();

        Running(const Running &) = delete;
        Running &operator=(const Running &) = delete;

    private:
        bool outer_;
    };
} // namespace ansekai::core::crashes
