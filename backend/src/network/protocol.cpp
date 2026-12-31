#include "ansekai/network/protocol.hpp"

#include "ansekai/network/gossip.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <vector>

/**
 * Usings
 */
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kReleaseMark = " · release "; // "1.2.0 · release 57" on a server from a release
constexpr std::chrono::seconds kReadEvery(10);

namespace
{
    std::mutex mutex;
    std::filesystem::path release_folder; // Where the release of this program was unpacked, empty when it isn't from one
    std::filesystem::path release_state;  // What release.sh installed last
    std::string software_text = ANSEKAI_VERSION;
    Clock::time_point read_at;

    // The folder of the release this program runs from: <release>/src/Ansekai/backend/build/ansekai. The path of the process itself,
    // current may point at another release by now
    std::filesystem::path folder_of_release()
    {
        std::error_code error;
        std::filesystem::path folder = std::filesystem::read_symlink("/proc/self/exe", error);

        for (int level = 0; level < 5; level++)
        {
            folder = folder.parent_path();
        }

        return !error && std::filesystem::is_regular_file(folder / "version", error) ? folder : std::filesystem::path();
    }

    // The sequence in a manifest, when it is one of the version
    std::optional<int64_t> sequence_of(const std::filesystem::path &path, const std::string &version)
    {
        std::ifstream file(path);
        json manifest = file ? json::parse(file, nullptr, false) : json();

        if (!manifest.is_object() || !manifest.contains("sequence") || !manifest["sequence"].is_number_integer())
        {
            return std::nullopt;
        }

        if (!version.empty() && (!manifest.contains("version") || manifest["version"] != version))
        {
            return std::nullopt;
        }

        return manifest["sequence"].get<int64_t>();
    }

    // The release that runs now. A folder unpacked by an older release.sh has no manifest of its own: the one of the state counts for it as long as
    // it names the same version
    std::optional<int64_t> running_release()
    {
        std::string version;

        if (!release_folder.empty())
        {
            std::ifstream file(release_folder / "version");

            std::getline(file, version);

            if (auto sequence = sequence_of(release_folder / "manifest.json", version))
            {
                return sequence;
            }

            if (version.empty())
            {
                return std::nullopt;
            }
        }

        return sequence_of(release_state / "manifest.json", version);
    }

    void read_again()
    {
        auto sequence = running_release();

        software_text = std::string(ANSEKAI_VERSION) + (sequence ? std::string(kReleaseMark) + std::to_string(*sequence) : "");
        read_at = Clock::now();
    }
} // namespace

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
std::string ansekai::network::protocol::software()
{
    std::scoped_lock lock(mutex);

    if (!release_state.empty() && Clock::now() - read_at >= kReadEvery)
    {
        read_again();
    }

    return software_text;
}

/**
 * Find the release of this server
 */
void ansekai::network::protocol::read_release(const std::string &state_path)
{
    std::scoped_lock lock(mutex);

    release_folder = folder_of_release();
    release_state = state_path;
    read_again();
}

/**
 * The release a server says it runs
 */
int64_t ansekai::network::protocol::release_of(std::string_view software)
{
    auto at = software.find(kReleaseMark);
    int64_t sequence = -1;

    if (at != std::string_view::npos)
    {
        std::string_view text = software.substr(at + kReleaseMark.size());
        std::from_chars(text.data(), text.data() + text.size(), sequence);
    }

    return sequence;
}

/**
 * Which of two builds is older
 */
bool ansekai::network::protocol::is_older(const std::string &software, const std::string &than)
{
    auto numbers = [](const std::string &text)
    {
        std::vector<int> parts;
        std::istringstream stream(text.substr(0, text.find(' ')));

        for (std::string part; std::getline(stream, part, '.') && !part.empty() && part.size() < 6 && std::ranges::all_of(part, [](char letter) { return letter >= '0' && letter <= '9'; });)
        {
            parts.push_back(std::stoi(part));
        }

        return parts;
    };

    return !numbers(software).empty() && numbers(software) < numbers(than);
}
