#include "ansekai/core/crashes.hpp"

#include <algorithm>
#include <csignal>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>

#include <fcntl.h>
#include <unistd.h>

/**
 * Constants
 */
constexpr std::size_t kNameSize = 16; // Hex digits of the name of a code
constexpr std::size_t kGameSize = 36; // An id
constexpr std::size_t kTimeSize = 12; // Digits of the seconds since 1970
constexpr std::size_t kTimeAt = kNameSize + 1 + kGameSize + 1;
constexpr std::size_t kLineSize = kTimeAt + kTimeSize + 1;
constexpr const char *kKnown = "--";  // After the deaths a process knew of when it wrote the record, the ones behind it are new
constexpr int64_t kNear = 24 * 60 * 60; // Seconds between two deaths that blame the code, one alone can be of something else that broke beside it
constexpr std::size_t kSignalStack = 64 * 1024;

namespace
{
    struct Record
    {
        std::mutex mutex;
        std::string path;
        std::string build;
        std::vector<std::string> deaths; // Lines: the name of the code, its game and when
        std::set<uint64_t> blamed;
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

            for (const std::string &text : kept.deaths)
            {
                out << text << "\n";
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
} // namespace

/**
 * Read the record and get ready to write
 */
std::vector<std::string> ansekai::core::crashes::watch(const std::string &path, const std::string &build)
{
    Record &kept = record();
    std::scoped_lock lock(kept.mutex);
    std::vector<std::string> games;
    std::ifstream in(path);
    std::string text;

    kept.path = path;
    kept.build = build;
    kept.deaths.clear();
    kept.blamed.clear();

    // Another build may have what was broken mended
    if (std::getline(in, text) && text == build)
    {
        while (std::getline(in, text))
        {
            if (text == kKnown)
            {
                games.clear();
                continue;
            }

            if (text.size() == kLineSize - 1 && text[kNameSize] == ' ')
            {
                kept.deaths.push_back(text);
                games.push_back(text.substr(kNameSize + 1, kGameSize));
            }
        }
    }

    auto name = [](const std::string &death) { return std::strtoull(death.substr(0, kNameSize).c_str(), nullptr, 16); };
    auto when = [](const std::string &death) { return static_cast<int64_t>(std::strtoull(death.c_str() + kTimeAt, nullptr, 10)); };

    for (std::size_t later = 0; later < kept.deaths.size(); later++)
    {
        for (std::size_t first = 0; first < later; first++)
        {
            if (name(kept.deaths[first]) == name(kept.deaths[later]) && when(kept.deaths[later]) - when(kept.deaths[first]) < kNear)
            {
                kept.blamed.insert(name(kept.deaths[later]));
            }
        }
    }

    // A death that stayed alone for a day is forgotten
    std::erase_if(kept.deaths, [&](const std::string &death) { return !kept.blamed.contains(name(death)) && ::time(nullptr) - when(death) >= kNear; });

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

    return games;
}

/**
 * The code of a game by its bytes
 */
uint64_t ansekai::core::crashes::name_of(std::string_view bytecode)
{
    uint64_t name = 14695981039346656037ull ^ bytecode.size();

    while (!bytecode.empty())
    {
        uint64_t word = 0;
        std::size_t size = std::min(bytecode.size(), sizeof(word));

        std::memcpy(&word, bytecode.data(), size);
        name = (name ^ word) * 1099511628211ull;
        name ^= name >> 32;
        bytecode.remove_prefix(size);
    }

    return name;
}

/**
 * Did the server die with this code twice in a day
 */
bool ansekai::core::crashes::blamed(uint64_t code)
{
    const Record &kept = record();

    // Only the start writes the list, before any code runs
    return !kept.blamed.empty() && kept.blamed.contains(code);
}

/**
 * Name the code that runs on this thread
 */
ansekai::core::crashes::Running::Running(uint64_t code, const std::string &game) : outer_(runs)
{
    if (outer_)
    {
        return;
    }

    give_stack();

    constexpr char kDigits[] = "0123456789abcdef";

    for (std::size_t digit = 0; digit < kNameSize; digit++)
    {
        line[digit] = kDigits[(code >> (60 - digit * 4)) & 15];
    }

    line[kNameSize] = ' ';
    std::memset(line + kNameSize + 1, '-', kGameSize);
    std::memcpy(line + kNameSize + 1, game.data(), std::min(game.size(), kGameSize));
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
