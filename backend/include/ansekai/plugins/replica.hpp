#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace ansekai::plugins
{
    class RoomLink;
} // namespace ansekai::plugins

// The state of a room that its players see, a map of keys to values that the code writes
// Every player gets only what changed since the state it has, a key travels as a small number after its first time
namespace ansekai::plugins::replica
{
    inline constexpr std::size_t kMaxKeySize = 200;
    inline constexpr std::size_t kMaxValueSize = 16 * 1024;
    inline constexpr std::size_t kMaxKeys = 10000;
    inline constexpr std::size_t kMaxBytes = 2 * 1024 * 1024;
    inline constexpr std::size_t kKeptRemovals = 512; // Changes a removal is remembered for, a player that missed one after that gets the whole state
    inline constexpr std::size_t kMaxRemovals = 10000; // Remembered at once, the oldest goes first
    inline constexpr std::size_t kMaxRemovedBytes = 1024 * 1024;

    // Packets of rooms in the binary format, a packet of a player starts with one of these, JSON starts with a brace
    inline constexpr uint8_t kCall = 0x81;  // Client: id, type and data, a reply comes
    inline constexpr uint8_t kInput = 0x82; // Client: a message without a reply
    inline constexpr uint8_t kAck = 0x83;   // Client: the newest state it has
    inline constexpr uint8_t kPong = 0x84;  // Client: the time of a ping
    inline constexpr uint8_t kMove = 0x85;  // Client: where one of its synced objects is now, without a reply
    inline constexpr uint8_t kReply = 0x91; // Server: id, status and body
    inline constexpr uint8_t kEvent = 0x92; // Server: name and data
    inline constexpr uint8_t kState = 0x93; // Server: a change of the state
    inline constexpr uint8_t kPing = 0x94;  // Server: the clock of the room and the ping of the player
    inline constexpr uint8_t kSync = 0x95;  // Server: the synced objects that moved

    // What one player has of the state
    struct Viewer
    {
        uint32_t base = 0;    // The change it has, 0 is nothing. It knows the number of every key that was there then
        bool reliable = true; // Every packet arrives, so what is sent counts as had, otherwise it has a change when it acks it
    };

    class Replica
    {
    public:
        // Write a value in the binary format, false when a limit is reached
        bool set(const std::string &key, std::string value);
        const std::string *get(const std::string &key) const;
        bool remove(const std::string &key);

        // The keys that start with a prefix, empty takes all of them
        std::vector<std::string> keys(std::string_view prefix) const;

        // Close the writes since the last call into a new change, the number of the newest change
        uint32_t flush();

        uint32_t current() const
        {
            return seq_;
        }

        // What a player is missing, empty when it has everything
        // A binary packet starts with kState, JSON is a room.state event, both carry the time of the room
        std::string delta(Viewer &viewer, double time, bool binary) const;

        // An unreliable player has a change now
        void ack(Viewer &viewer, uint32_t seq) const;

        std::size_t memory() const
        {
            return bytes_ + entries_.size() * (sizeof(Entry) + kNode) + removed_bytes_;
        }

    private:
        static constexpr std::size_t kNode = 96; // What a key takes besides its text and its value

        struct Entry
        {
            uint32_t id = 0;
            uint32_t born = 0; // The change that made the key
            uint32_t seq = 0; // The change that wrote it last
            std::string value;
        };

        struct Removal
        {
            uint32_t seq = 0;
            uint32_t id = 0;
            uint32_t born = 0;
            std::string key;

            std::size_t size() const
            {
                return key.size() + kNode;
            }
        };

        // The oldest removal goes, a player that hasn't heard of it gets the whole state
        void forget_removal();

        std::unordered_map<std::string, Entry> entries_;
        std::deque<Removal> removed_;
        std::size_t removed_bytes_ = 0;
        uint32_t forgotten_ = 0; // The newest change with a removal that is not in the list anymore
        std::size_t bytes_ = 0;
        uint32_t seq_ = 0;
        uint32_t next_id_ = 1;
        bool dirty_ = false;
    };

    // Push the ansekai.room.state table for the code of a room
    void open(lua_State *state, RoomLink &room);
} // namespace ansekai::plugins::replica
