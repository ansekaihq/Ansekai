#include "ansekai/network/protocol.hpp"

#include "ansekai/network/gossip.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>

namespace
{
    std::string software_text = ANSEKAI_VERSION;
}

/**
 * The format to send in
 */
int ansekai::network::protocol::sending()
{
    int format = kNewest;

    for (const auto &[name, health] : ansekai::network::gossip::health())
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
int ansekai::network::protocol::of(const http::Request &request)
{
    std::string_view text = request.header(kHeader);
    int format = 1;

    if (!text.empty() && std::from_chars(text.data(), text.data() + text.size(), format).ec != std::errc{})
    {
        return 0;
    }

    return format;
}

/**
 * The build this server runs
 */
const std::string &ansekai::network::protocol::software()
{
    return software_text;
}

/**
 * Read the release of this server
 */
void ansekai::network::protocol::read_release(const std::string &state_path)
{
    // release.sh keeps the manifest of the release it installed, a server built from source has none
    std::ifstream file(std::filesystem::path(state_path) / "manifest.json");
    auto manifest = nlohmann::json::parse(file, nullptr, false);

    if (manifest.is_object() && manifest.contains("sequence") && manifest["sequence"].is_number_integer())
    {
        software_text = std::string(ANSEKAI_VERSION) + " · release " + std::to_string(manifest["sequence"].get<int64_t>());
    }
}
