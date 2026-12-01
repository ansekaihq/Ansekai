#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ansekai::realtime
{
    class Hub;

    // Who hears a change
    enum class Reader
    {
        Anyone,
        Players, // A channel that showed a good token lately
        Nobody
    };

    // A live connection of a client, it leaves the hub when its owner drops it
    class Channel : public std::enable_shared_from_this<Channel>
    {
    public:
        using Push = std::function<void(const std::string &data, bool binary)>; // Binary only for clients of rooms that asked for it

        Channel(Hub &hub, uint64_t id, std::string game_id, Push push);

        // Destructor
        ~Channel();

        Channel(const Channel &) = delete;
        Channel &operator=(const Channel &) = delete;

        // Listen to a path and everything under it, false means that this channel listens to too many paths
        bool subscribe(const std::string &path);

        // Stop listening to a path
        void unsubscribe(const std::string &path);

        // Stop listening to everything
        void clear();

        // Send text to the client of this channel, a room talks to its players through here
        void send(const std::string &text);

        // Send bytes of the binary format of rooms, a WebSocket gets a binary frame
        void send_binary(const std::string &bytes);

        // Say if the client showed a good token now, it has to show one again before this runs out
        void set_player(bool signed_in);

        // Is the last good token recent enough
        bool is_player() const;

    private:
        friend class Hub;

        Hub &hub_;
        uint64_t id_;
        std::string game_id_;
        Push push_;
        std::set<std::string> paths_; // The mutex of the hub guards this
        std::atomic<int64_t> player_until_ = 0;
    };

    // Who listens to which path, changes find their listeners without walking all of them
    class Hub
    {
    public:
        // Create a channel for a game, the push can run on any thread
        std::shared_ptr<Channel> channel(std::string game_id, Channel::Push push);

        // Give a change to the channels of its path and of the paths above it, the result is how many got it
        int publish(const std::string &game_id, std::string_view path, Reader reader, const std::string &text);

        // How many clients have a live connection to this server now, every connection has one channel
        int64_t open() const;

        // The same for each game that has one
        std::unordered_map<std::string, int64_t> open_by_game();

    private:
        friend class Channel;

        using Listeners = std::map<uint64_t, std::weak_ptr<Channel>>;

        // The caller holds the mutex
        void remove(const std::string &game_id, const std::string &path, uint64_t id);

        std::mutex mutex_;
        std::unordered_map<std::string, std::unordered_map<std::string, Listeners>> games_;
        uint64_t next_id_ = 0;
        std::atomic<int64_t> open_ = 0;
        std::mutex count_mutex_;
        std::unordered_map<std::string, int64_t> by_game_;
    };

    // Get the hub of this process
    Hub &hub();
} // namespace ansekai::realtime
