#pragma once

#include <sys/socket.h>

#include <chrono>
#include <cstdint>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Blocking work on a socket between members that ends in time, whatever the other side or a name server does
namespace ansekai::network::sockets
{
    using Clock = std::chrono::steady_clock;

    struct Address
    {
        sockaddr_storage value{};
        socklen_t size = 0;
    };

    // The addresses of a host, none when the name has no address, nothing at all when the name server didn't answer
    using Found = std::optional<std::vector<Address>>;

    // Look a host up. A name server that is slow holds a thread of its own and never the caller, who waits for the answer as long as it wants.
    // The type is SOCK_STREAM or SOCK_DGRAM, a family leaves the addresses of the other one out
    std::future<Found> lookup(const std::string &host, uint16_t port, int type, int family = AF_UNSPEC);

    // Connect over TCP, -1 when no address of the host took it in time
    int connect(const std::string &host, uint16_t port, Clock::time_point until);

    // A side that went away without a word is noticed: probes on a quiet connection, and bytes that nobody takes end it
    void watch(int fd);

    // Write everything, false when the time is over, when the other side took nothing for a few seconds or when the connection broke.
    // Some of the bytes may be on their way then, the connection is good for nothing more
    bool write_all(int fd, std::string_view data, Clock::time_point until);

    // Read exactly this many bytes, without a time it waits as long as the connection lives
    bool read_all(int fd, char *data, std::size_t size, std::optional<Clock::time_point> until = std::nullopt);
} // namespace ansekai::network::sockets
