#include "ansekai/core/crashes.hpp"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

/**
 * Constants
 */
constexpr std::size_t kGameSize = 36; // An id, of the game and of its account
constexpr std::size_t kTimeSize = 12; // Digits of the seconds since 1970
constexpr std::size_t kAccountAt = kGameSize + 1;
constexpr std::size_t kTimeAt = kAccountAt + kGameSize + 1;
constexpr std::size_t kLineSize = kTimeAt + kTimeSize + 1;
constexpr const char *kKnown = "--";  // After the deaths a process knew of when it wrote the record, the ones behind it are new
constexpr int64_t kDay = 24 * 60 * 60;
constexpr int64_t kNear = kDay;         // Seconds between two deaths that blame a game, one alone can be of something else that broke beside it
constexpr int64_t kRemembered = 7 * kDay;
constexpr std::size_t kDeathsOfGame = 2;
constexpr std::size_t kDeathsOfAccount = 3; // Of all its games together, one more than of a game: two of its games may have met the same fault by chance
constexpr int kLongestRest = 2;             // Times a rest of a day doubles
constexpr std::size_t kSignalStack = 64 * 1024;

namespace
{
    struct Record
    {
        std::shared_mutex mutex;
        std::string path;
        std::string build;
        std::vector<ansekai::core::crashes::Death> deaths;
        std::map<std::string, int64_t> games; // That rest, and until when
        std::map<std::string, int64_t> accounts;
        std::atomic<bool> any = false; // Nearly always nobody rests, then a run of code doesn't ask for the mutex
    };

    Record &record()
    {
        static Record instance;

        return instance;
    }

    // What the handler reads: it may only touch what is ready before it runs
    int file = -1;
    thread_local char line[kLineSize];
    thread_local bool runs = false;

    // The thread died: the clock, one write and the signal again are all that is safe here. This handler is gone after its first call, so the signal ends
    // the process like before. One that somebody sent, like the watchdog of systemd, says nothing about the code on this thread
    void write_line(int signal, siginfo_t *info, void *)
    {
        if (runs && file >= 0 && info->si_code != SI_USER)
        {
            auto seconds = static_cast<uint64_t>(::time(nullptr));

            for (std::size_t digit = kTimeSize; digit > 0; digit--)
            {
                line[kTimeAt + digit - 1] = static_cast<char>('0' + seconds % 10);
                seconds /= 10;
            }

            [[maybe_unused]] auto written = ::write(file, line, kLineSize);
        }

        ::raise(signal);
    }

    // Code that calls itself too deep dies without room on its own stack, the handler has one
    void give_stack()
    {
        thread_local std::unique_ptr<std::byte[]> stack;

        if (!stack)
        {
            stack = std::make_unique<std::byte[]>(kSignalStack);

            stack_t place{};

            place.ss_sp = stack.get();
            place.ss_size = kSignalStack;
            sigaltstack(&place, nullptr);
        }
    }

    // Everything the record knows into a new file that takes the place of the old one, the caller holds the mutex
    void write_record(Record &kept)
    {
        std::string part = kept.path + ".part";

        {
            std::ofstream out(part, std::ios::trunc);

            out << kept.build << "\n";

            for (const auto &death : kept.deaths)
            {
                out << death.game << " " << (death.account.empty() ? std::string(kGameSize, '-') : death.account) << " " << std::format("{:0{}}", death.at, kTimeSize) << "\n";
            }

            out << kKnown << "\n";
        }

        std::error_code failed;

        std::filesystem::rename(part, kept.path, failed);

        int opened = ::open(kept.path.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC);

        // The number of the file stays, a thread that dies right now writes into the old one or into the new one
        if (file >= 0 && opened >= 0)
        {
            ::dup3(opened, file, O_CLOEXEC);
            ::close(opened);
        }
        else if (file < 0)
        {
            file = opened;
        }
    }

    // Until when somebody rests who brought these deaths, 0 for not at all: a day for the first time, twice as long for every death after that
    int64_t rest_after(std::vector<int64_t> times, std::size_t needed)
    {
        std::ranges::sort(times);

        if (times.size() < needed || times.back() - times[times.size() - needed] >= kNear)
        {
            return 0;
        }

        return times.back() + (kDay << std::min<std::size_t>(times.size() - needed, kLongestRest));
    }

    std::map<std::string, int64_t> rests_of(const std::vector<ansekai::core::crashes::Death> &deaths, std::string ansekai::core::crashes::Death::*who, std::size_t needed)
    {
        std::map<std::string, std::vector<int64_t>> times;
        std::map<std::string, int64_t> until;

        for (const auto &death : deaths)
        {
            if (!(death.*who).empty())
            {
                times[death.*who].push_back(death.at);
            }
        }

        for (const auto &[name, all] : times)
        {
            if (int64_t end = rest_after(all, needed); end > ::time(nullptr))
            {
                until[name] = end;
            }
        }

        return until;
    }

    // Who rests by the deaths it knows, the caller holds the mutex
    void find_rests(Record &kept)
    {
        kept.games = rests_of(kept.deaths, &ansekai::core::crashes::Death::game, kDeathsOfGame);
        kept.accounts = rests_of(kept.deaths, &ansekai::core::crashes::Death::account, kDeathsOfAccount);
        kept.any = !kept.games.empty() || !kept.accounts.empty();
    }
} // namespace

/**
 * Read the record and get ready to write
 */
std::vector<ansekai::core::crashes::Death> ansekai::core::crashes::watch(const std::string &path, const std::string &build)
{
    Record &kept = record();
    std::unique_lock lock(kept.mutex);
    std::ifstream in(path);
    std::string text;

    kept.path = path;
    kept.build = build;
    kept.deaths.clear();

    // Another build may have what was broken mended
    if (std::getline(in, text) && text == build)
    {
        while (std::getline(in, text))
        {
            if (text == kKnown)
            {
                std::ranges::for_each(kept.deaths, [](Death &death) { death.fresh = false; });
                continue;
            }

            if (text.size() != kLineSize - 1 || text[kAccountAt - 1] != ' ' || text[kTimeAt - 1] != ' ')
            {
                continue;
            }

            Death death{text.substr(0, kGameSize), text.substr(kAccountAt, kGameSize), static_cast<int64_t>(std::strtoull(text.c_str() + kTimeAt, nullptr, 10)), true};

            if (death.account.front() == '-')
            {
                death.account.clear();
            }

            // One of a clock that was ahead counts as one of now, or it would rest somebody for years. The record keeps it like that, so it gets old
            death.at = std::min<int64_t>(death.at, ::time(nullptr));

            if (::time(nullptr) - death.at < kRemembered)
            {
                kept.deaths.push_back(std::move(death));
            }
        }
    }

    find_rests(kept);
    write_record(kept);

    // A sanitizer has handlers of its own that tell more
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    struct sigaction action{};

    action.sa_sigaction = write_line;
    action.sa_flags = static_cast<int>(SA_SIGINFO | SA_RESETHAND | SA_ONSTACK);
    sigemptyset(&action.sa_mask);

    for (int signal : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL})
    {
        sigaction(signal, &action, nullptr);
    }
#endif

    return kept.deaths;
}

/**
 * Does the code of a game rest here
 */
bool ansekai::core::crashes::resting(const std::string &game, const std::string &account)
{
    Record &kept = record();

    if (!kept.any)
    {
        return false;
    }

    auto rests = [](const std::map<std::string, int64_t> &until, const std::string &who)
    {
        auto found = until.find(who);

        return found != until.end() && ::time(nullptr) < found->second;
    };

    std::shared_lock lock(kept.mutex);

    return rests(kept.games, game) || (!account.empty() && rests(kept.accounts, account));
}

/**
 * List what rests here
 */
std::vector<ansekai::core::crashes::Rest> ansekai::core::crashes::rests()
{
    Record &kept = record();
    std::vector<Rest> all;
    std::shared_lock lock(kept.mutex);

    for (const auto &[game, until] : kept.games)
    {
        if (::time(nullptr) < until)
        {
            all.push_back({game, "", until});
        }
    }

    for (const auto &[account, until] : kept.accounts)
    {
        if (::time(nullptr) < until)
        {
            all.push_back({"", account, until});
        }
    }

    return all;
}

/**
 * Let the code of a game or an account run again
 */
bool ansekai::core::crashes::lift(const std::string &game, const std::string &account)
{
    Record &kept = record();
    std::unique_lock lock(kept.mutex);

    if ((game.empty() || !kept.games.contains(game)) && (account.empty() || !kept.accounts.contains(account)))
    {
        return false;
    }

    std::erase_if(kept.deaths, [&](const Death &death) { return (!game.empty() && death.game == game) || (!account.empty() && death.account == account); });
    find_rests(kept);
    write_record(kept);

    return true;
}

/**
 * Name the game this thread works for
 */
ansekai::core::crashes::Running::Running(const std::string &game, const std::string &account) : outer_(runs)
{
    if (outer_)
    {
        return;
    }

    give_stack();
    std::memset(line, '-', kTimeAt);
    std::memcpy(line, game.data(), std::min(game.size(), kGameSize));
    std::memcpy(line + kAccountAt, account.data(), std::min(account.size(), kGameSize));
    line[kAccountAt - 1] = ' ';
    line[kTimeAt - 1] = ' ';
    line[kLineSize - 1] = '\n';
    runs = true;
}

/**
 * Destructor
 */
ansekai::core::crashes::Running::~Running()
{
    runs = outer_;
}
