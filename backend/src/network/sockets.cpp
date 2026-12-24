#include "ansekai/network/sockets.hpp"

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <memory>
#include <system_error>
#include <thread>

/**
 * Usings
 */
using ansekai::network::sockets::Address;
using ansekai::network::sockets::Clock;
using ansekai::network::sockets::Found;

/**
 * Constants
 */
constexpr std::chrono::seconds kStalled(5);     // The other side took no byte for this long
constexpr int kProbeAfter = 15;                 // Seconds a connection is quiet before the kernel asks whether the other side is there
constexpr int kProbeEvery = 5;
constexpr int kProbes = 3;
constexpr unsigned kUnacknowledged = 10'000;    // Milliseconds sent bytes wait for a word of the other side
constexpr int kMaxLookups = 256;                // Threads that wait for a name server at once

namespace
{
    std::atomic<int> lookups{0};

    Found addresses(const std::string &host, uint16_t port, int type, int family, int flags)
    {
        addrinfo hints{};
        addrinfo *found = nullptr;

        hints.ai_family = family;
        hints.ai_socktype = type;
        hints.ai_flags = flags;

        int result = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found);

        if (result == EAI_NONAME || result == EAI_NODATA)
        {
            return std::vector<Address>();
        }

        if (result != 0)
        {
            return std::nullopt;
        }

        std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> guard(found, freeaddrinfo);
        std::vector<Address> list;

        for (const addrinfo *item = found; item != nullptr; item = item->ai_next)
        {
            Address &address = list.emplace_back();

            std::memcpy(&address.value, item->ai_addr, item->ai_addrlen);
            address.size = item->ai_addrlen;
        }

        return list;
    }

    // Milliseconds for poll, rounded up so it doesn't spin through the last one
    int left(Clock::time_point until)
    {
        auto rest = std::chrono::ceil<std::chrono::milliseconds>(until - Clock::now()).count();

        return static_cast<int>(std::clamp<int64_t>(rest, 0, 60'000));
    }

    // Wait for an event, 0 when the time is over
    int wait_for(int fd, short events, Clock::time_point until)
    {
        for (;;)
        {
            pollfd wait{fd, events, 0};
            int ready = ::poll(&wait, 1, left(until));

            if (ready > 0 || (ready < 0 && errno != EINTR))
            {
                return ready;
            }

            if (ready == 0 && Clock::now() >= until)
            {
                return 0;
            }
        }
    }
} // namespace

/**
 * The addresses of a host
 */
std::future<Found> ansekai::network::sockets::lookup(const std::string &host, uint16_t port, int type, int family)
{
    auto promise = std::make_shared<std::promise<Found>>();
    auto future = promise->get_future();

    // An address needs no name server
    if (auto known = addresses(host, port, type, family, AI_NUMERICHOST); known && !known->empty())
    {
        promise->set_value(std::move(known));
        return future;
    }

    if (lookups.fetch_add(1) >= kMaxLookups)
    {
        lookups--;
        promise->set_value(std::nullopt);
        return future;
    }

    try
    {
        std::thread([promise, host, port, type, family]
        {
            auto found = addresses(host, port, type, family, 0);

            lookups--;
            promise->set_value(std::move(found));
        }).detach();
    }
    catch (const std::system_error &)
    {
        lookups--;
        promise->set_value(std::nullopt);
    }

    return future;
}

/**
 * Connect over TCP
 */
int ansekai::network::sockets::connect(const std::string &host, uint16_t port, Clock::time_point until)
{
    auto found = lookup(host, port, SOCK_STREAM);

    if (found.wait_until(until) != std::future_status::ready)
    {
        return -1;
    }

    auto list = found.get().value_or(std::vector<Address>());
    auto remaining = static_cast<int64_t>(list.size());

    for (const Address &address : list)
    {
        // An address that swallows everything leaves the next ones their part of the time
        auto mine = Clock::now() + (until - Clock::now()) / remaining--;
        int fd = ::socket(address.value.ss_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);

        if (fd < 0)
        {
            continue;
        }

        int error = 0;
        socklen_t size = sizeof(error);

        if (::connect(fd, reinterpret_cast<const sockaddr *>(&address.value), address.size) == 0 ||
            (errno == EINPROGRESS && wait_for(fd, POLLOUT, mine) > 0 && ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0))
        {
            int on = 1;

            // No waiting for small frames
            ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
            watch(fd);

            return fd;
        }

        ::close(fd);
    }

    return -1;
}

/**
 * Notice a side that went away
 */
void ansekai::network::sockets::watch(int fd)
{
    int on = 1;

    ::setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kProbeAfter, sizeof(kProbeAfter));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kProbeEvery, sizeof(kProbeEvery));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kProbes, sizeof(kProbes));
    ::setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, &kUnacknowledged, sizeof(kUnacknowledged));
}

/**
 * Write everything in time
 */
bool ansekai::network::sockets::write_all(int fd, std::string_view data, Clock::time_point until)
{
    while (!data.empty())
    {
        ssize_t written = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL | MSG_DONTWAIT);

        if (written > 0)
        {
            data.remove_prefix(static_cast<std::size_t>(written));

            // A side that takes a byte now and then keeps nobody longer than the call may take
            if (!data.empty() && Clock::now() >= until)
            {
                return false;
            }

            continue;
        }

        if (written < 0 && errno == EINTR)
        {
            continue;
        }

        if (written == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || wait_for(fd, POLLOUT, std::min(until, Clock::now() + kStalled)) <= 0)
        {
            return false;
        }
    }

    return true;
}

/**
 * Read this many bytes
 */
bool ansekai::network::sockets::read_all(int fd, char *data, std::size_t size, std::optional<Clock::time_point> until)
{
    while (size > 0)
    {
        ssize_t got = ::recv(fd, data, size, MSG_DONTWAIT);

        if (got > 0)
        {
            data += got;
            size -= static_cast<std::size_t>(got);

            if (size > 0 && until && Clock::now() >= *until)
            {
                return false;
            }

            continue;
        }

        if (got < 0 && errno == EINTR)
        {
            continue;
        }

        if (got == 0 || (errno != EAGAIN && errno != EWOULDBLOCK))
        {
            return false;
        }

        // Without a time the thread sleeps until something comes or the connection is shut down
        if (until ? wait_for(fd, POLLIN, *until) <= 0 : wait_for(fd, POLLIN, Clock::now() + std::chrono::hours(1)) < 0)
        {
            return false;
        }
    }

    return true;
}
