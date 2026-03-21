#pragma once

#include "anteiku/players/players.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace anteiku::plugins
{
    struct Handler
    {
        std::string kind; // rpc, hook or job
        std::string name;
        bool public_call = false;
        int every_seconds = 0;
    };

    struct Compiled
    {
        std::string bytecode;
        std::string error; // Empty when the code is good
    };

    struct Inspection
    {
        std::vector<Handler> handlers;
        std::string error; // Empty when the code is good
    };

    enum class Outcome
    {
        Done,
        Failed,      // The plugin called anteiku.fail, this is an answer and not a bug
        Crashed,     // An error in the code
        TimedOut,    // Too much time
        OutOfMemory  // Too much memory
    };

    struct Run
    {
        const players::GameAccess &access; // The module of the plugins, its game is the only one the code can touch
        const std::string &plugin;
        const std::string &bytecode;
        std::string kind;
        std::string name;
        nlohmann::json params;
        std::optional<std::string> player_id;
    };

    struct RunResult
    {
        Outcome outcome = Outcome::Crashed;
        nlohmann::json value;
        std::string code; // What anteiku.fail said
        std::string error; // What went wrong, only the owner of the game sees this
        std::vector<std::string> logs;
        int64_t micros = 0; // Time inside the code, the waits for the database don't count
    };

    // Turn source into bytecode, bytecode never comes from anywhere else because Luau doesn't check it
    Compiled compile(const std::string &source);

    // Run the top of the code to learn what it offers, it can't touch any data
    Inspection inspect(const std::string &name, const std::string &bytecode);

    // Run a handler in a fresh machine, nothing stays behind and nothing can reach another run
    RunResult run(const Run &request);
} // namespace anteiku::plugins
