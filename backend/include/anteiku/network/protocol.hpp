#pragma once

#include "anteiku/http/request.hpp"

#include <string_view>

// What servers send each other has a format with a number: gossip packets, calls between servers, tickets and certificates
// A server reads a range of formats and sends the newest that every member reads, so servers on different builds still understand each other
// A change of a format takes two releases: the first reads the new format and still sends the old one,
// the second sends the new one once every member reads it, a later one stops reading the old one
namespace anteiku::network::protocol
{
    inline constexpr int kOldest = 1; // The oldest format this build still reads
    inline constexpr int kNewest = 1; // The newest format this build reads and can send

    inline constexpr std::string_view kHeader = "X-Anteiku-Protocol";
    inline constexpr std::string_view kSoftware = ANTEIKU_VERSION;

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

    // The format a call between servers says it is in, a call without one is from before formats had numbers and is 1
    int of(const http::Request &request);
} // namespace anteiku::network::protocol
