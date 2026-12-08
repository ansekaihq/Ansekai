#include "ansekai/network/updating.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

using json = nlohmann::json;

namespace
{
    std::filesystem::path folder;
    std::chrono::seconds empty_for(600);

    std::atomic<bool> active = false;
    std::atomic<int64_t> deadline = 0;
    std::atomic<int64_t> rooms_left = 0;
    std::mutex file_mutex; // The ticker reads the request while the admin may move its deadline

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // A file is replaced in one rename, release.sh never reads half of it
    void write_file(const std::filesystem::path &path, const json &value)
    {
        std::filesystem::path part = path.string() + ".part";

        {
            std::ofstream file(part, std::ios::trunc);
            file << value.dump();

            if (!file)
            {
                return;
            }
        }

        std::error_code error;
        std::filesystem::rename(part, path, error);
    }
} // namespace

/**
 * Configure
 */
void ansekai::network::updating::configure(const core::Config &config)
{
    folder = config.update_path;
    empty_for = std::chrono::seconds(config.update_empty_seconds);
}

/**
 * The state of the update
 */
ansekai::network::updating::State ansekai::network::updating::state()
{
    return {active.load(), deadline.load(), rooms_left.load()};
}

/**
 * How long an empty room stays
 */
std::chrono::seconds ansekai::network::updating::empty_close()
{
    return empty_for;
}

/**
 * Read the request and tell the rooms left
 */
void ansekai::network::updating::refresh(int64_t rooms)
{
    if (folder.empty())
    {
        return;
    }

    std::scoped_lock lock(file_mutex);
    std::ifstream file(folder / "request.json");
    json request = file ? json::parse(file, nullptr, false) : json();

    // No request, or one release.sh took back after it installed
    if (!request.is_object() || !request.contains("deadline") || !request["deadline"].is_number_integer())
    {
        if (active.exchange(false))
        {
            std::error_code error;
            std::filesystem::remove(folder / "status.json", error);
        }

        return;
    }

    deadline = request["deadline"].get<int64_t>();
    rooms_left = rooms;
    active = true;

    // The time tells release.sh that this server still runs, a status that got old belongs to a server that stopped
    write_file(folder / "status.json", {{"rooms", rooms}, {"deadline", deadline.load()}, {"at", now_ms()}});
}

/**
 * Move the deadline
 */
bool ansekai::network::updating::set_deadline(int64_t value)
{
    std::scoped_lock lock(file_mutex);

    if (!active)
    {
        return false;
    }

    std::ifstream file(folder / "request.json");
    json request = file ? json::parse(file, nullptr, false) : json();

    if (!request.is_object())
    {
        return false;
    }

    // Only sooner, a later one would keep players on a server that waits for its release
    value = std::min(value, deadline.load());
    request["deadline"] = value;
    write_file(folder / "request.json", request);
    deadline = value;

    return true;
}
