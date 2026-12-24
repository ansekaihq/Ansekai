#include "ansekai/core/crashes.hpp"
#include "ansekai/plugins/vm.hpp"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

namespace crashes = ansekai::core::crashes;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    const std::string kGame = "6b1a5a0c-0000-4000-8000-000000000001";
    const std::string kPath = std::filesystem::temp_directory_path() / ("ansekai-crashes-" + std::to_string(getpid()));

    // A server that dies with this code, by a signal, by an abort or with a stack that is full
    template <typename Death> int dies(uint64_t code, Death death, const std::string &build = "1.0")
    {
        pid_t child = fork();

        if (child == 0)
        {
            crashes::watch(kPath, build);

            if (code != 0)
            {
                crashes::Running running(code, kGame);

                death();
                _exit(0);
            }

            death();
            _exit(0);
        }

        int status = 0;

        waitpid(child, &status, 0);

        return WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    }

    volatile int depth = 0;

    // Never ends, the compiler can't know that
    int too_deep(int level)
    {
        volatile char room[4096];

        room[level % 4096] = static_cast<char>(level);
        depth = depth + 1;

        return depth < 0 ? 0 : too_deep(level + 1) + room[level % 4096];
    }

    void code_it_died_with_twice_stays_out()
    {
        uint64_t code = crashes::name_of("the bytecode of a loop");
        uint64_t other = crashes::name_of("the bytecode of another");

        ANSEKAI_CHECK(code != other && code == crashes::name_of("the bytecode of a loop"));

        // The signal of the death stays what it was
        ANSEKAI_CHECK(dies(code, [] { std::abort(); }) == SIGABRT);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0") == std::vector<std::string>{kGame});
        ANSEKAI_CHECK(!crashes::blamed(code));

        ANSEKAI_CHECK(dies(code, [] { std::raise(SIGSEGV); }) == SIGSEGV);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0") == std::vector<std::string>{kGame});
        ANSEKAI_CHECK(crashes::blamed(code) && !crashes::blamed(other));

        // A death is told once, the blame stays
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").empty() && crashes::blamed(code));

        // One death alone is forgotten after a day, what the server died with twice isn't
        ANSEKAI_CHECK(dies(other, [] { std::abort(); }) == SIGABRT);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").size() == 1 && !crashes::blamed(other));

        // The death with the other code was days ago
        {
            std::ifstream in(kPath);
            std::string record((std::istreambuf_iterator<char>(in)), {});
            std::size_t line = record.find(std::format("{:016x}", other));

            ANSEKAI_CHECK(line != std::string::npos);
            record.replace(line + 54, 12, "001700000000");
            std::ofstream(kPath) << record;
        }

        ANSEKAI_CHECK(dies(other, [] { std::abort(); }) == SIGABRT);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").size() == 1 && !crashes::blamed(other) && crashes::blamed(code));

        // Another build starts over
        ANSEKAI_CHECK(crashes::watch(kPath, "1.1").empty() && !crashes::blamed(code));
    }

    // systemd ends a server that hangs with a signal of its own: it ends at once, and nobody's code did it
    void a_signal_from_outside_ends_it_too()
    {
        ANSEKAI_CHECK(dies(crashes::name_of("sent"), [] { ::kill(getpid(), SIGABRT); }) == SIGABRT);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").empty());
    }

    void a_death_without_code_blames_nobody()
    {
        ANSEKAI_CHECK(dies(0, [] { std::abort(); }) == SIGABRT);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").empty());
    }

    void a_full_stack_is_written_too()
    {
        ANSEKAI_CHECK(dies(crashes::name_of("deep"), [] { too_deep(0); }) == SIGSEGV);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").size() == 1);
    }

    void blamed_code_says_why_it_does_not_run()
    {
        auto code = ansekai::plugins::compile("ansekai.tick(function() end)").bytecode;

        for (int death = 0; death < 2; death++)
        {
            ANSEKAI_CHECK(dies(crashes::name_of(code), [] { std::abort(); }, "2.0") == SIGABRT);
        }

        crashes::watch(kPath, "2.0");

        ansekai::plugins::LoopMachine machine({}, "test", code);

        ANSEKAI_CHECK(machine.error().find("ended more than once") != std::string::npos && !machine.has("tick"));
        ANSEKAI_CHECK(ansekai::plugins::inspect("test", code, kGame).error == machine.error());
        ANSEKAI_CHECK(ansekai::plugins::LoopMachine({}, "test", ansekai::plugins::compile("ansekai.tick(function() print(1) end)").bytecode).error().empty());
    }
} // namespace

int main()
{
    code_it_died_with_twice_stays_out();
    a_signal_from_outside_ends_it_too();
    a_death_without_code_blames_nobody();
    a_full_stack_is_written_too();
    blamed_code_says_why_it_does_not_run();

    std::filesystem::remove(kPath);
    std::puts("crashes tests passed");

    return 0;
}
