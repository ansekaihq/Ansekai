#include "ansekai/core/crashes.hpp"
#include "ansekai/plugins/vm.hpp"

#include <csignal>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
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
    const std::string kOther = "6b1a5a0c-0000-4000-8000-000000000002";
    const std::string kAccount = "7c1a5a0c-0000-4000-8000-000000000001";
    constexpr int64_t kDay = 24 * 60 * 60;
    const std::string kPath = std::filesystem::temp_directory_path() / ("ansekai-crashes-" + std::to_string(getpid()));

    // A server that dies while code of this game runs, by a signal, by an abort or with a stack that is full. Of none it dies by itself
    template <typename Death> int dies(const std::string &game, Death death, const std::string &build = "1.0", const std::string &account = kAccount)
    {
        pid_t child = fork();

        if (child == 0)
        {
            crashes::watch(kPath, build);

            if (!game.empty())
            {
                crashes::Running running(game, account);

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

    // The games of the deaths nobody heard of yet
    std::vector<std::string> fresh(const std::string &build = "1.0")
    {
        std::vector<std::string> games;

        for (const auto &death : crashes::watch(kPath, build))
        {
            if (death.fresh)
            {
                games.push_back(death.game);
            }
        }

        return games;
    }

    // A record of deaths so many seconds ago, the last line says that they are known. Without an account like a room of a home that didn't say it
    void wrote(const std::vector<std::pair<std::string, int64_t>> &deaths, const std::string &account = std::string(36, '-'))
    {
        std::ofstream out(kPath);

        out << "1.0\n";

        for (const auto &[game, ago] : deaths)
        {
            out << std::format("{} {} {:012}\n", game, account, ::time(nullptr) - ago);
        }

        out << "--\n";
    }

    void a_game_it_died_with_twice_rests()
    {
        // The signal of the death stays what it was
        ANSEKAI_CHECK(dies(kGame, [] { std::abort(); }) == SIGABRT);
        ANSEKAI_CHECK(fresh() == std::vector<std::string>{kGame});
        ANSEKAI_CHECK(!crashes::resting(kGame, kAccount));

        ANSEKAI_CHECK(dies(kGame, [] { std::raise(SIGSEGV); }) == SIGSEGV);
        ANSEKAI_CHECK(fresh() == std::vector<std::string>{kGame});

        // Another game rests for nothing it didn't do, whatever code it has
        ANSEKAI_CHECK(crashes::resting(kGame, "") && !crashes::resting(kOther, kAccount));

        // A death is told once, the rest stays
        ANSEKAI_CHECK(fresh().empty() && crashes::resting(kGame, kAccount));

        // Another build starts over
        ANSEKAI_CHECK(fresh("1.1").empty() && !crashes::resting(kGame, kAccount));
    }

    void a_rest_ends_and_gets_longer()
    {
        auto rests = [](const std::vector<std::pair<std::string, int64_t>> &deaths)
        {
            wrote(deaths);
            crashes::watch(kPath, "1.0");

            return crashes::resting(kGame, "");
        };

        // Two deaths far from each other are of something else that broke beside it, two near ones cost a day
        ANSEKAI_CHECK(!rests({{kGame, 100}, {kGame, 100 + kDay}}));
        ANSEKAI_CHECK(rests({{kGame, 100}, {kGame, 200}}) && rests({{kGame, kDay - 100}, {kGame, kDay}}));
        ANSEKAI_CHECK(!rests({{kGame, kDay + 1}, {kGame, kDay + 2}}));

        // One more costs two days and the next four, longer than that nobody rests
        ANSEKAI_CHECK(rests({{kGame, kDay + 1}, {kGame, kDay + 2}, {kGame, 2 * kDay}}) && !rests({{kGame, 2 * kDay + 1}, {kGame, 2 * kDay + 2}, {kGame, 3 * kDay}}));
        ANSEKAI_CHECK(rests({{kGame, 3 * kDay}, {kGame, 3 * kDay + 1}, {kGame, 3 * kDay + 2}, {kGame, 3 * kDay + 3}}));
        ANSEKAI_CHECK(!rests({{kGame, 4 * kDay + 1}, {kGame, 4 * kDay + 2}, {kGame, 4 * kDay + 3}, {kGame, 4 * kDay + 4}, {kGame, 4 * kDay + 5}}));

        // A clock that was years ahead at a death makes nobody rest for years
        ANSEKAI_CHECK(rests({{kGame, -400 * kDay}, {kGame, -400 * kDay}}));

        // The record keeps the time it counted with, so these deaths get old like others
        for (const auto &death : crashes::watch(kPath, "1.0"))
        {
            ANSEKAI_CHECK(death.at <= ::time(nullptr));
        }

        std::ifstream kept(kPath);
        std::string text((std::istreambuf_iterator<char>(kept)), {});

        ANSEKAI_CHECK(text.find(std::format("{:012}", ::time(nullptr) + 399 * kDay).substr(0, 5)) == std::string::npos);

        // What is no line of a death is left out, like one of a server before this
        std::ofstream(kPath) << "1.0\n0123456789abcdef " << kGame << " 001700000000\n" << kGame << " 001700000000\nnothing\n";
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").empty());
    }

    // One that makes a new game for every death: the third one ends it for all of its games, also for those it makes after that
    void an_account_rests_with_all_of_its_games()
    {
        const std::string kNew = "6b1a5a0c-0000-4000-8000-000000000003";

        wrote({{kGame, 300}, {kOther, 200}}, kAccount);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").size() == 2 && crashes::rests().empty());
        ANSEKAI_CHECK(!crashes::resting(kGame, kAccount) && !crashes::resting(kOther, kAccount));

        // The third one through the handler, it writes the account beside the game
        ANSEKAI_CHECK(dies(kNew, [] { std::abort(); }) == SIGABRT);
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").back().account == kAccount);
        ANSEKAI_CHECK(crashes::resting("6b1a5a0c-0000-4000-8000-000000000004", kAccount) && !crashes::resting(kGame, "another") && !crashes::resting(kGame, ""));

        // Deaths of a room whose home didn't say the account blame the game alone
        wrote({{kGame, 300}, {kOther, 200}, {kNew, 100}});
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").back().account.empty() && !crashes::resting(kGame, kAccount) && !crashes::resting(kGame, ""));
        std::filesystem::remove(kPath);
    }

    // The wrong one rests: an admin lets it run again, now and after the next start, and the others stay where they are
    void an_admin_lifts_a_rest()
    {
        wrote({{kGame, 300}, {kGame, 200}, {kOther, 200}, {kOther, 100}}, kAccount);
        crashes::watch(kPath, "1.0");
        ANSEKAI_CHECK(crashes::rests().size() == 3 && crashes::resting(kGame, "") && crashes::resting(kOther, ""));

        ANSEKAI_CHECK(crashes::lift(kGame, "") && !crashes::lift(kGame, "") && !crashes::lift("", "") && !crashes::lift("", "another"));
        ANSEKAI_CHECK(!crashes::resting(kGame, kAccount) && crashes::resting(kOther, ""));

        // The record forgot them too, and a death after that is written into the new file
        ANSEKAI_CHECK(crashes::watch(kPath, "1.0").size() == 2 && !crashes::resting(kGame, "") && crashes::resting(kOther, ""));

        wrote({{kGame, 300}, {kOther, 200}, {kOther, 100}}, kAccount);
        crashes::watch(kPath, "1.0");
        ANSEKAI_CHECK(crashes::resting(kGame, kAccount) && crashes::lift("", kAccount) && crashes::rests().empty());
        std::filesystem::remove(kPath);
    }

    // systemd ends a server that hangs with a signal of its own: it ends at once, and nobody's code did it
    void a_signal_from_outside_ends_it_too()
    {
        ANSEKAI_CHECK(dies(kGame, [] { ::kill(getpid(), SIGABRT); }) == SIGABRT);
        ANSEKAI_CHECK(fresh().empty());
    }

    void a_death_without_code_blames_nobody()
    {
        ANSEKAI_CHECK(dies("", [] { std::abort(); }) == SIGABRT);
        ANSEKAI_CHECK(fresh().empty());
    }

    void a_full_stack_is_written_too()
    {
        ANSEKAI_CHECK(dies(kGame, [] { too_deep(0); }) == SIGSEGV);
        ANSEKAI_CHECK(fresh().size() == 1);
    }

    void code_that_rests_says_why()
    {
        auto code = ansekai::plugins::compile("ansekai.tick(function() end)").bytecode;

        for (int death = 0; death < 2; death++)
        {
            ANSEKAI_CHECK(dies(kGame, [] { std::abort(); }, "2.0") == SIGABRT);
        }

        crashes::watch(kPath, "2.0");

        ansekai::players::GameAccess access{.game_id = kGame};
        ansekai::plugins::LoopMachine machine(access, "test", code);

        ANSEKAI_CHECK(machine.error().find("ended more than once") != std::string::npos && !machine.has("tick"));
        ANSEKAI_CHECK(ansekai::plugins::inspect("test", code, kGame, "").error == machine.error());

        // The same code of another game runs
        access.game_id = kOther;
        ANSEKAI_CHECK(ansekai::plugins::LoopMachine(access, "test", code).error().empty() && ansekai::plugins::inspect("test", code, kOther, "").error != machine.error());
    }
} // namespace

int main()
{
    a_game_it_died_with_twice_rests();
    a_rest_ends_and_gets_longer();
    an_account_rests_with_all_of_its_games();
    an_admin_lifts_a_rest();
    a_signal_from_outside_ends_it_too();
    a_death_without_code_blames_nobody();
    a_full_stack_is_written_too();
    code_that_rests_says_why();

    std::filesystem::remove(kPath);
    std::puts("crashes tests passed");

    return 0;
}
