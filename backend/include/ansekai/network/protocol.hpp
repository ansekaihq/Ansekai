#pragma once

#include "ansekai/http/request.hpp"

#include <cstdint>
#include <string>
#include <string_view>

// What servers send each other has a format with a number: gossip packets, calls between servers, tickets and certificates
// A server reads a range of formats and sends the newest that every member reads, so servers on different builds still understand each other
// A change of a format takes two releases: the first reads the new format and still sends the old one,
// the second sends the new one once every member reads it, a later one stops reading the old one
namespace ansekai::network::protocol
{
    // 2: every member signs gossip, its calls and the hello of its connections with a key of its own, the main signs that key into its certificate
    // A member that has no key yet still speaks 1, so a network updates one server at a time; the release after the whole network has 2 stops reading 1
    inline constexpr int kOldest = 2; // The oldest format this build still reads: every member signs with a key of its own, the key of gossip alone opens nothing
    // 3: a signed call names its receiver and is good once, and a member signs what it writes to ScyllaDB; nothing else looks different on the wire
    inline constexpr int kNewest = 3; // The newest format this build reads and can send

    inline constexpr std::string_view kHeader = "X-Ansekai-Protocol";

    // Can this build read the format
    constexpr bool readable(int format)
    {
        return format >= kOldest && format <= kNewest;
    }

    // Do two ranges share a format
    constexpr bool overlaps(int oldest, int newest)
    {
        return oldest <= kNewest && newest >= kOldest;
    }

    // The format to send in: the newest that this server and every member it heard of read
    int sending();

    // The build this server runs: the version, and the number of the release when it was installed from one
    // The number is read again now and then: the main may give the release that runs here a new one, without an install
    std::string software();

    // Find the release this server runs, once at the start before any thread asks for software
    // The folder its program lies in says which it is, not what was installed last: that one may have gone back since
    void read_release(const std::string &state_path);

    // The release in what a server says of its build, -1 for one built from source or not heard of yet
    int64_t release_of(std::string_view software);

    // Is a build of an older version than another one, by the numbers of both. One that says nothing isn't
    bool is_older(const std::string &software, const std::string &than);

    // The format a call between servers says it is in, a call without one is from before formats had numbers and is 1
    int of(const http::Request &request);
} // namespace ansekai::network::protocol
