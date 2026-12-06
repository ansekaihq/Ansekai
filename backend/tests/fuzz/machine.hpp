#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/plugins/vm.hpp"

#include "check.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

// The machine of a loop, as a game runs it: the code is the developer's, and through it the numbers players send.
// Nothing reaches a database: calls of ansekai.data fail at once like a database that refuses, which the code sees as an error
namespace fuzz
{
    inline void run_loop(const std::string &source, int ticks, double seconds)
    {
        static const bool configured = []
        {
            ansekai::db::configure("postgresql:///fuzz?host=/nonexistent-fuzz-socket&connect_timeout=1", std::chrono::seconds(1));
            return true;
        }();
        (void)configured;

        auto compiled = ansekai::plugins::compile(source);

        if (!compiled.error.empty())
        {
            if (std::getenv("FUZZ_PRINT") != nullptr)
            {
                std::fprintf(stderr, "compile: %s\n", compiled.error.c_str());
            }

            return;
        }

        ansekai::players::GameAccess access;
        access.game_id = "00000000-0000-0000-0000-000000000000";
        access.module = "plugins";

        ansekai::plugins::LoopMachine machine(access, "fuzz", compiled.bytecode);

        if (!machine.error().empty())
        {
            if (std::getenv("FUZZ_PRINT") != nullptr)
            {
                std::fprintf(stderr, "load: %s\n", machine.error().c_str());
            }

            return;
        }

        for (int count = 0; count < ticks; count++)
        {
            ansekai::plugins::Tick tick;
            tick.phase = count == 0 ? "start" : "tick";
            tick.seconds = seconds;
            tick.count = count;
            tick.rate = 60;
            tick.budget = std::chrono::milliseconds(50);

            auto result = machine.step(tick);

            // The limits of a machine hold whatever the code did, and a promise the fuzzer checks in the code holds
            FUZZ_CHECK(machine.memory() <= 17 * 1024 * 1024);
            FUZZ_CHECK(!result.code.starts_with("fuzz-"));

            if (result.outcome == ansekai::plugins::Outcome::OutOfMemory)
            {
                return;
            }
        }
    }
} // namespace fuzz
