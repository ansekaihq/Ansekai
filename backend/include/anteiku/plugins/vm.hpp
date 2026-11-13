#pragma once

#include "anteiku/players/players.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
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
        int64_t cpu_micros = 0; // Time the thread really ran, this is billed
        int64_t byte_seconds = 0; // The most memory of the run, held for as long as the run took
    };

    // One step of a loop
    struct Tick
    {
        std::string phase; // start, tick or stop
        double seconds = 0; // Time since the last tick
        int64_t count = 0;
        int rate = 0;
        std::chrono::microseconds budget{0}; // Time this step can spend inside the code
        std::function<void()> before_data = nullptr; // Runs before the first call that reaches data, a step that never does costs no transaction
    };

    struct TickResult
    {
        Outcome outcome = Outcome::Crashed;
        std::string code;
        std::string error;
        std::vector<std::string> logs;
        int64_t micros = 0;
        int64_t cpu_micros = 0; // Time the thread really ran, this is billed
    };

    // A machine that stays between ticks, so the variables of the code are still there on the next one
    // It belongs to one thread at a time, but it can change threads between steps
    class LoopMachine
    {
    public:
        // Load the code and run its top, error() says if that failed
        LoopMachine(players::GameAccess access, std::string name, const std::string &bytecode);

        // Destructor
        ~LoopMachine();

        LoopMachine(const LoopMachine &) = delete;
        LoopMachine &operator=(const LoopMachine &) = delete;

        // Get what went wrong while loading, empty when the code is good
        const std::string &error() const;

        // Does the code offer this phase
        bool has(const std::string &phase) const;

        // Run a step, a phase that the code doesn't offer does nothing
        TickResult step(const Tick &tick);

        // Get the bytes that the machine holds now
        std::size_t memory() const;

    private:
        struct State;

        std::unique_ptr<State> state_;
    };

    // Turn source into bytecode, bytecode never comes from anywhere else because Luau doesn't check it
    Compiled compile(const std::string &source);

    // Run the top of the code to learn what it offers, it can't touch any data
    Inspection inspect(const std::string &name, const std::string &bytecode);

    // Run a handler in a fresh machine, nothing stays behind and nothing can reach another run
    RunResult run(const Run &request);
} // namespace anteiku::plugins
