#include "anteiku/network/protocol.hpp"

#include "anteiku/network/gossip.hpp"

#include <algorithm>
#include <charconv>

/**
 * The format to send in
 */
int anteiku::network::protocol::sending()
{
    int format = kNewest;

    for (const auto &[name, health] : anteiku::network::gossip::health())
    {
        if (health.status != "dead")
        {
            format = std::min(format, health.newest == 0 ? 1 : health.newest);
        }
    }

    return std::max(format, kOldest);
}

/**
 * The format of a call between servers
 */
int anteiku::network::protocol::of(const http::Request &request)
{
    std::string_view text = request.header(kHeader);
    int format = 1;

    if (!text.empty() && std::from_chars(text.data(), text.data() + text.size(), format).ec != std::errc{})
    {
        return 0;
    }

    return format;
}
