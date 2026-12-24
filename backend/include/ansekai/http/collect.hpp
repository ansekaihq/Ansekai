#pragma once

#include <cstddef>
#include <string>

namespace ansekai::http
{
    // The body of an answer that curl reads. One that is longer than the limit ends the transfer: a server that never stops sending
    // would fill the memory long before its time is over
    struct Collected
    {
        std::string body;
        std::size_t limit = 32 * 1024 * 1024; // As much as a call between members takes on every transport
    };

    // For CURLOPT_WRITEFUNCTION, with a Collected as CURLOPT_WRITEDATA
    std::size_t collect(char *data, std::size_t size, std::size_t count, void *collected);
} // namespace ansekai::http
