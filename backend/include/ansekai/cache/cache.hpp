#pragma once

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

namespace ansekai::cache
{
    inline constexpr std::size_t kMaxValueSize = 12 * 1024; // A request has 16 KB, like Player Data
    inline constexpr int64_t kMaxTtlSeconds = 30 * 24 * 60 * 60;
    inline constexpr int64_t kEntryOverhead = 440; // What the bookkeeping of one key costs in memory, it counts too
    inline constexpr int64_t kIndexOverhead = 580; // The same of a key on disk, the store remembers where it is
    inline constexpr int64_t kDiskOverhead = 96;   // What a key on disk takes there besides its name and its value
    inline constexpr std::size_t kMaxPlayerKeys = 1000; // Of one player in one game, a new key above it takes the place of its oldest one

    // Where a value lives, the game picks it for every key
    enum class Tier
    {
        Memory, // Fast and small, the plan keeps a part of the memory of the server for the account
        Disk    // Larger and a little slower, it counts against the cloud saves. Its name and its bookkeeping stay in memory and count there
    };

    // A key belongs to one player, or to the whole game when the player is empty
    struct Key
    {
        std::string game;
        std::string player;
        std::string name;
    };

    struct Entry
    {
        std::string key;
        std::string value; // JSON
        Tier tier = Tier::Memory;
        int64_t expires_at = 0; // Milliseconds since 1970, 0 when it never runs out
    };

    // The account a write counts for and what its plan allows
    struct Owner
    {
        std::string account;
        int64_t memory = 0;     // The part of memory that is always there, less when the accounts here use more of theirs than there is
        int64_t disk = 0;       // The cloud saves that the cache may take
        int64_t disk_room = 0;  // What the cloud saves of the account have free now, its cache on disk not counted
        int64_t game_disk = -1; // What the game allows itself on disk inside the plan, -1 is all of the plan
    };

    struct Write
    {
        std::string value; // JSON
        Tier tier = Tier::Memory;
        int64_t ttl_seconds = 0; // 0 never runs out
        bool only_new = false;   // Nothing happens when the key is there
    };

    enum class Result
    {
        Done,
        Exists,     // Only a new key was asked for
        NotANumber,
        Full,       // Not even after dropping old keys
        Failed      // The disk didn't take it
    };

    struct Usage
    {
        int64_t memory = 0;
        int64_t disk = 0;
        int64_t keys = 0;
    };

    // Open the store of the disk part, it starts empty every time, and set the memory of this server for every cache
    void open(const std::string &path, int64_t memory_budget);

    // Is the text a good tier name
    std::optional<Tier> tier_named(std::string_view name);

    // Get the name of a tier
    const char *tier_name(Tier tier);

    // Get a value, empty means that it isn't there or ran out
    std::optional<Entry> get(const Key &key);

    // Write a value, an old key on the other tier moves
    Result set(const Owner &owner, const Key &key, const Write &write, Entry &entry);

    // Add to a number in one step, a missing key starts from zero and is made on the tier of the write
    Result increment(const Owner &owner, const Key &key, double amount, const Write &write, Entry &entry);

    // Delete a value, false means that it wasn't there
    bool remove(const Key &key);

    // Forget every key of a game, for a game that stopped or was deleted
    void drop_game(const std::string &game);

    // Forget every key of a player, for a player that was deleted: a key without an end would stay for good
    void drop_player(const std::string &game, const std::string &player);

    // What a game keeps in the cache
    Usage game_usage(const std::string &game);

    // Drop the oldest keys of an account on disk until it keeps at most these bytes there, for a smaller plan
    void shrink_account(const std::string &account, int64_t disk_bytes);

    // Drop the oldest keys of a game on disk until it keeps at most these bytes there, for a smaller limit of its own
    void shrink_game(const std::string &game, int64_t disk_bytes);

    // What an account keeps on disk here, it is part of its cloud saves
    int64_t disk_bytes(const std::string &account);

    // Drop keys of the account on disk, the oldest first, until the bytes are free, cloud saves come before the cache
    // False when the cache of the account had less than that
    bool make_room(const std::string &account, int64_t bytes);

    // The memory of this server that every cache shares, and what is used of it
    Usage node_usage();
    int64_t memory_budget();

    // Did every account have the part of its plan lately, false when the plans together give more memory than there is and it ran out
    bool keeps_promises();

    // Forget keys that ran out, delete what was thrown away and shrink the disk store now and then, on the current thread until the stop
    void run(std::stop_token stop);
} // namespace ansekai::cache
