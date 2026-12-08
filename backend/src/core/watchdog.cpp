#include "ansekai/core/watchdog.hpp"

#include <curl/curl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>

/**
 * Constants
 */
constexpr long kAskSeconds = 10; // A server that takes longer than this to answer is as good as hung
constexpr std::chrono::minutes kStartAtMost(5); // Migrations and the first connections may take longer than systemd waits

namespace
{
    std::size_t ignore(char *, std::size_t size, std::size_t count, void *)
    {
        return size * count;
    }

    // Any answer counts, a 503 of a database that is down is a server that lives; restarting it wouldn't help
    bool answers(const std::string &url)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kAskSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ignore);

        return curl_easy_perform(curl.get()) == CURLE_OK;
    }

    // The message of sd_notify, written by hand so the server needs no libsystemd
    void notify(const std::string &socket_path, const char *message)
    {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;

        if (socket_path.empty() || socket_path.size() >= sizeof(address.sun_path))
        {
            return;
        }

        std::memcpy(address.sun_path, socket_path.data(), socket_path.size());

        // A name that starts with @ is in the abstract namespace
        if (address.sun_path[0] == '@')
        {
            address.sun_path[0] = '\0';
        }

        int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);

        if (fd < 0)
        {
            return;
        }

        sendto(fd, message, std::strlen(message), MSG_NOSIGNAL, reinterpret_cast<sockaddr *>(&address),
               static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + socket_path.size()));
        close(fd);
    }
} // namespace

/**
 * Ask the server and tell systemd
 */
void ansekai::core::watchdog::run(std::stop_token stop, const Config &config)
{
    const char *socket_path = std::getenv("NOTIFY_SOCKET");
    const char *usec = std::getenv("WATCHDOG_USEC");

    if (socket_path == nullptr || usec == nullptr || std::atoll(usec) <= 0)
    {
        return;
    }

    // Three asks fit in the time systemd gives, one slow answer doesn't restart the server
    auto every = std::chrono::microseconds(std::atoll(usec)) / 3;
    std::string host = config.address.empty() || config.address == "0.0.0.0" ? "127.0.0.1" : config.address == "::" ? "[::1]" : config.address;
    std::string url = "http://" + (host.find(':') != std::string::npos && host.front() != '[' ? "[" + host + "]" : host) + ":" + std::to_string(config.port) + "/api/health";
    std::mutex wait_mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(wait_mutex);

    auto started = std::chrono::steady_clock::now();
    bool answered = false;

    std::cerr << "watchdog of systemd every " << std::chrono::duration_cast<std::chrono::seconds>(every).count() << " s" << std::endl;

    do
    {
        // Until the server first answers it is starting, systemd hears it lives for a while anyway
        if (answers(url))
        {
            answered = true;
            notify(socket_path, "WATCHDOG=1");
        }
        else if (!answered && std::chrono::steady_clock::now() - started < kStartAtMost)
        {
            notify(socket_path, "WATCHDOG=1");
        }
        else
        {
            std::cerr << "the server didn't answer its own /api/health, systemd restarts it if this holds" << std::endl;
        }
        // wait_for gives back the predicate: the stop of the server ends the watchdog, a time that passed asks again
    } while (!wake.wait_for(lock, stop, every, [&stop] { return stop.stop_requested(); }));
}
