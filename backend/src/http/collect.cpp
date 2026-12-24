#include "ansekai/http/collect.hpp"

/**
 * Take a part of an answer
 */
std::size_t ansekai::http::collect(char *data, std::size_t size, std::size_t count, void *collected)
{
    auto &into = *static_cast<Collected *>(collected);
    std::size_t bytes = size * count;

    // Fewer bytes than there were tells curl to stop
    if (bytes > into.limit - into.body.size())
    {
        return 0;
    }

    into.body.append(data, bytes);

    return bytes;
}
