#include "ansekai/cache/cache.hpp"

#include "ansekai/core/disk.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/rooms/watch.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::cache::Entry;
using ansekai::cache::Key;
using ansekai::cache::Owner;
using ansekai::cache::Result;
using ansekai::cache::Tier;
using ansekai::cache::Usage;
using ansekai::cache::Write;
using ansekai::core::thread_loop;
using ansekai::core::wait_for;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kBucket = "cache";
constexpr std::size_t kStripes = 64;
constexpr std::size_t kInline = 8;   // Objects a call deletes itself
constexpr std::size_t kAtOnce = 500; // Keys that go while the lock is held
constexpr std::chrono::seconds kSweepPeriod(5);
constexpr std::chrono::minutes kCompactPeriod(10); // Like the store of the files, sooner when there is a reason
constexpr std::chrono::seconds kCompactPause(30);
constexpr std::chrono::minutes kBrokenFor(10);
constexpr int kShareRounds = 8;  // Enough to share the memory well, more would only move the last bytes
constexpr int kSharesAMemory = 256; // The parts are worked out again once this part of the memory was written, it asks every account,
constexpr std::chrono::milliseconds kShareFor(1000); // and after this at the latest
constexpr double kCompactBelow = 0.5;
constexpr uint64_t kSegmentSize = 64ull << 20; // The segment that is written now can't be compacted, it is small here
constexpr uint64_t kDeadBytes = 256ull << 20;  // More than this beside the values is a reason
constexpr uint64_t kNoObject = std::numeric_limits<uint64_t>::max();

namespace
{
    struct Item;
    struct Account;
    struct Game;

    using Order = std::list<Item *>;
    using Expiries = std::multimap<int64_t, Item *>;

    // There can be millions, so an item names nothing twice: its game and its account are the ones of the maps below
    struct Item
    {
        std::string id;
        std::string value;  // Only in memory
        Account *account = nullptr;
        Game *game = nullptr;
        uint64_t object = kNoObject; // Only on disk, every write gets a new one so a late delete never hits a newer value
        int64_t size = 0;            // On its tier
        int64_t expires_at = 0;
        uint16_t player_size = 0;    // The part of the id before the name of the key
        Tier tier = Tier::Memory;
        uint64_t used = 0; // Grows with every use, it says which of two keys was used last
        Order::iterator in_account;
        Order::iterator in_game;
        Order::iterator in_player; // Only for a key of a player
        Expiries::iterator expiry;
    };

    // Keys of one tier from the one used last. An account, a game and a player each have their own: whoever needs the oldest key of one of them
    // takes it from the end, looking for it among the keys of the others would hold everyone up
    struct Orders
    {
        Order memory;
        Order disk;

        Order &of(Tier tier)
        {
            return tier == Tier::Memory ? memory : disk;
        }
    };

    struct Account
    {
        std::string id;
        int64_t memory = 0; // With what its keys on disk take in memory
        int64_t disk = 0;
        int64_t guarantee = 0; // From the plan, the last write tells it
        Orders orders;
    };

    struct Game
    {
        std::string id;
        Usage usage;
        Orders orders;
    };

    std::mutex mutex; // Never held while the disk works, and only for kAtOnce keys when many go
    std::unordered_map<std::string_view, std::unique_ptr<Item>> items; // By their own id
    Expiries expiries;
    std::unordered_map<std::string, Account> accounts; // One without keys goes with the next sweep
    std::unordered_map<std::string, Game> games;
    std::unordered_map<std::string, Order> players; // By the start of the id, with the game and the player
    Usage node;
    uint64_t uses = 0;
    int64_t budget = 0;
    double share = 1;                          // How much of its plan every account has for sure, as it was worked out last
    int64_t share_at = 0;
    int64_t since_share = 0;                   // Bytes that were written after that
    std::atomic<int64_t> broke_promise_at = 0; // When a part was smaller than its plan says

    std::shared_ptr<kura::Store> store;
    std::atomic<uint64_t> next_object = 0;
    std::atomic<bool> short_of_room = false; // The disk didn't take a value

    // Writes of one key wait for each other, so a read and the write after it can't lose a change
    std::array<std::mutex, kStripes> stripes;

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string id_of(const Key &key)
    {
        // A zero character can't be part of an id or a key name
        return key.game + '\0' + key.player + '\0' + key.name;
    }

    // The part of an id that names the player, empty for a key of the whole game
    std::string player_of(const Item &item)
    {
        return item.player_size > item.game->id.size() + 2 ? item.id.substr(0, item.player_size) : "";
    }

    // What an item takes in memory. One on disk leaves its value there, the store keeps where it is
    int64_t memory_of(const Item &item)
    {
        return item.tier == Tier::Memory ? item.size : static_cast<int64_t>(item.id.size()) + ansekai::cache::kIndexOverhead;
    }

    std::string object_name(uint64_t object)
    {
        return "o" + std::to_string(object);
    }

    std::mutex &stripe_of(const std::string &id)
    {
        return stripes[std::hash<std::string>{}(id) % kStripes];
    }

    bool expired(const Item &item, int64_t now)
    {
        return item.expires_at != 0 && item.expires_at <= now;
    }

    void count(const Item &item, int64_t sign)
    {
        int64_t memory = sign * memory_of(item);
        int64_t disk = item.tier == Tier::Disk ? sign * item.size : 0;

        item.account->memory += memory;
        item.account->disk += disk;
        item.game->usage.memory += memory;
        item.game->usage.disk += disk;
        item.game->usage.keys += sign;
        node.memory += memory;
        node.disk += disk;
        node.keys += sign;
    }

    // Take an item out of everything, the object of a disk item is left to the caller to delete after the lock
    void unlink(Item *item, std::vector<uint64_t> &objects)
    {
        count(*item, -1);
        item->account->orders.of(item->tier).erase(item->in_account);
        item->game->orders.of(item->tier).erase(item->in_game);

        if (std::string player = player_of(*item); !player.empty())
        {
            Order &order = players[player];

            order.erase(item->in_player);

            if (order.empty())
            {
                players.erase(player);
            }
        }

        if (item->expiry != expiries.end())
        {
            expiries.erase(item->expiry);
        }

        if (item->object != kNoObject)
        {
            objects.push_back(item->object);
        }

        if (item->game->usage.keys == 0)
        {
            std::string game = item->game->id;

            games.erase(game);
        }

        // Its id is the key of the map, so the item outlives its place there
        auto gone = std::move(items.find(item->id)->second);

        items.erase(gone->id);
    }

    void delete_objects(const std::vector<uint64_t> &objects)
    {
        if (!store)
        {
            return;
        }

        tsunagi::Loop &loop = thread_loop();

        for (uint64_t number : objects)
        {
            std::string object = object_name(number);

            // A delete that fails leaves garbage until the next start, the key is already gone
            if (auto removed = wait_for<void>(loop, [&](kura::DoneCallback done) { store->remove(loop, kBucket, object, std::move(done)); }); !removed)
            {
                std::cerr << "cache delete failed: " << kura::describe(removed.error()) << std::endl;
            }
        }
    }

    // Objects of many keys at once are deleted by the thread of run(), nobody waits for the disk there
    std::mutex garbage_mutex;
    std::condition_variable_any garbage_there;
    std::vector<uint64_t> garbage;

    void throw_away(std::vector<uint64_t> objects)
    {
        if (objects.empty())
        {
            return;
        }

        std::lock_guard lock(garbage_mutex);

        garbage.insert(garbage.end(), objects.begin(), objects.end());
        garbage_there.notify_all();
    }

    // The objects of what one call replaced. It deletes the few of a usual write itself, so writes never come faster than the disk deletes
    void forget(std::vector<uint64_t> objects)
    {
        if (objects.size() > kInline)
        {
            throw_away(std::move(objects));
        }
        else
        {
            delete_objects(objects);
        }
    }

    // Find a key that is still alive, one that ran out goes now
    Item *find(const std::string &id, std::vector<uint64_t> &objects)
    {
        auto found = items.find(id);

        if (found == items.end())
        {
            return nullptr;
        }

        if (expired(*found->second, now_ms()))
        {
            unlink(found->second.get(), objects);
            return nullptr;
        }

        return found->second.get();
    }

    void set_expiry(Item &item, int64_t expires_at)
    {
        if (item.expiry != expiries.end())
        {
            expiries.erase(item.expiry);
        }

        item.expires_at = expires_at;
        item.expiry = expires_at != 0 ? expiries.emplace(expires_at, &item) : expiries.end();
    }

    void touch(Item &item)
    {
        Order &in_account = item.account->orders.of(item.tier);
        Order &in_game = item.game->orders.of(item.tier);

        in_account.splice(in_account.begin(), in_account, item.in_account);
        in_game.splice(in_game.begin(), in_game, item.in_game);
        item.used = ++uses;
    }

    // The key used the longest ago, but never the one that is written now
    Item *oldest(const Order &order, const Item *keep)
    {
        auto found = std::find_if(order.rbegin(), order.rend(), [keep](const Item *item) { return item != keep; });

        return found == order.rend() ? nullptr : *found;
    }

    // How much of its plan every account has for sure while the memory is full, 1 is all of it. Only what an account really uses of its part counts: a big
    // plan with a few keys takes nothing from the others. When they use more of their parts than there is, the parts are smaller by as much, whoever came
    // first, and what the ones below theirs leave free is for the rest
    double fair_share(const Account &writer, int64_t grow)
    {
        auto wanted = [&](const Account &account) { return static_cast<double>(account.memory + (&account == &writer ? grow : 0)); };
        double room = static_cast<double>(budget);
        double used = 0;

        for (const auto &[name, account] : accounts)
        {
            used += std::min(wanted(account), static_cast<double>(account.guarantee));
        }

        if (used <= room)
        {
            return 1;
        }

        broke_promise_at = now_ms();

        // From the least it can be up: every round the accounts that need less than their part leave the rest of it to the others
        double share = 0;

        for (int round = 0; round < kShareRounds; round++)
        {
            double content = 0;
            double hungry = 0;

            for (const auto &[name, account] : accounts)
            {
                double part = static_cast<double>(account.guarantee) * share;

                (wanted(account) <= part ? content : hungry) += wanted(account) <= part ? wanted(account) : static_cast<double>(account.guarantee);
            }

            double next = hungry > 0 ? (room - content) / hungry : 1;

            if (next <= share)
            {
                break;
            }

            share = next;
        }

        return std::min(share, 1.0);
    }

    // The oldest key among the accounts that hold more than their part, on either tier: a key on disk takes memory too
    Item *oldest_lent(const Item *keep, double share)
    {
        Item *victim = nullptr;

        for (auto &[name, account] : accounts)
        {
            if (static_cast<double>(account.memory) <= static_cast<double>(account.guarantee) * share)
            {
                continue;
            }

            for (Item *item : {oldest(account.orders.memory, keep), oldest(account.orders.disk, keep)})
            {
                if (item != nullptr && (victim == nullptr || item->used < victim->used))
                {
                    victim = item;
                }
            }
        }

        return victim;
    }

    // Free memory for a write: keys above the part of their account go, the oldest first. When nobody has more than that, the account that writes
    // makes room for itself
    bool fit_memory(Account &account, int64_t grow, const Item *keep, std::vector<uint64_t> &objects)
    {
        if (grow <= 0 || node.memory + grow <= budget)
        {
            return true;
        }

        auto work_out = [&]
        {
            share = fair_share(account, grow);
            share_at = now_ms();
            since_share = 0;
        };

        // Thousands of accounts take a while to ask, and a few writes don't change how the memory is shared
        bool fresh = since_share >= budget / kSharesAMemory || now_ms() - share_at > kShareFor.count();

        if (fresh)
        {
            work_out();
        }

        since_share += grow;

        while (node.memory + grow > budget)
        {
            Item *victim = oldest_lent(keep, share);

            // Nobody has more than its part by the numbers of a moment ago: an account that came since then may have none yet
            if (victim == nullptr && !fresh)
            {
                work_out();
                fresh = true;
                continue;
            }

            if (victim == nullptr)
            {
                Item *in_memory = oldest(account.orders.memory, keep);
                Item *on_disk = oldest(account.orders.disk, keep);

                victim = in_memory == nullptr || (on_disk != nullptr && on_disk->used < in_memory->used) ? on_disk : in_memory;
            }

            if (victim == nullptr)
            {
                return false;
            }

            unlink(victim, objects);
        }

        return true;
    }

    // A player that has as many keys as one may have loses the one it made first
    void fit_player(const std::string &player, std::vector<uint64_t> &objects)
    {
        for (auto found = players.find(player); found != players.end() && found->second.size() >= ansekai::cache::kMaxPlayerKeys; found = players.find(player))
        {
            unlink(found->second.back(), objects);
        }
    }

    // Free disk for a write inside the account, the oldest keys first
    bool fit_disk(Account &account, int64_t grow, int64_t cap, const Item *keep, std::vector<uint64_t> &objects)
    {
        while (grow > 0 && account.disk + grow > cap)
        {
            Item *victim = oldest(account.orders.disk, keep);

            if (victim == nullptr)
            {
                return false;
            }

            unlink(victim, objects);
        }

        return true;
    }

    // Free disk for a write inside the game, the oldest keys of that game first
    bool fit_game(const std::string &game, int64_t grow, int64_t cap, const Item *keep, std::vector<uint64_t> &objects)
    {
        // The game goes with its last key, so it is looked for again each time
        auto held = [&game]() -> Game *
        {
            auto found = games.find(game);

            return found != games.end() ? &found->second : nullptr;
        };

        for (Game *there = held(); grow > 0 && (there != nullptr ? there->usage.disk : 0) + grow > cap; there = held())
        {
            Item *victim = there != nullptr ? oldest(there->orders.disk, keep) : nullptr;

            if (victim == nullptr)
            {
                return false;
            }

            unlink(victim, objects);
        }

        return true;
    }

    Item *make_item(const Owner &owner, const Key &key, const std::string &id, Tier tier)
    {
        auto item = std::make_unique<Item>();
        Item *raw = item.get();

        raw->id = id;
        raw->game = &games[key.game];
        raw->game->id = key.game;
        raw->account = &accounts[owner.account];
        raw->account->id = owner.account;
        raw->player_size = static_cast<uint16_t>(id.size() - key.name.size());
        raw->tier = tier;
        raw->expiry = expiries.end();

        auto stand = [raw](Order &order)
        {
            order.push_front(raw);

            return order.begin();
        };

        raw->in_account = stand(raw->account->orders.of(tier));
        raw->in_game = stand(raw->game->orders.of(tier));
        raw->used = ++uses;

        if (std::string player = player_of(*raw); !player.empty())
        {
            raw->in_player = stand(players[player]);
        }

        items.emplace(raw->id, std::move(item));

        return raw;
    }

    Entry entry_of(const Item &item, const std::string &value)
    {
        return {item.id.substr(item.player_size), value, item.tier, item.expires_at};
    }

    std::optional<std::string> read_object(const std::string &object)
    {
        tsunagi::Loop &loop = thread_loop();
        auto reader = store->get(loop, kBucket, object);

        if (!reader)
        {
            return std::nullopt;
        }

        std::string bytes(static_cast<std::size_t>(reader->remaining()), '\0');
        std::size_t filled = 0;

        while (filled < bytes.size())
        {
            auto count = wait_for<std::size_t>(loop, [&](kura::Callback<std::size_t> done)
            {
                reader->read(std::span<char>(bytes.data() + filled, bytes.size() - filled), std::move(done));
            });

            if (!count || *count == 0)
            {
                return std::nullopt;
            }

            filled += *count;
        }

        return bytes;
    }

    std::optional<Entry> read(const std::string &id)
    {
        std::vector<uint64_t> objects;
        std::string object;
        Entry entry;
        bool there = false;

        {
            std::lock_guard lock(mutex);

            if (Item *item = find(id, objects); item != nullptr)
            {
                touch(*item);

                if (item->tier == Tier::Memory)
                {
                    return entry_of(*item, item->value);
                }

                there = true;
                object = object_name(item->object);
                entry = entry_of(*item, "");
            }
        }

        // One that ran out goes from the disk after the lock, everyone else goes on meanwhile
        forget(objects);

        if (!there)
        {
            return std::nullopt;
        }

        // A reader keeps working when a newer write deletes the object meanwhile
        auto value = read_object(object);

        if (!value)
        {
            return std::nullopt;
        }

        entry.value = std::move(*value);

        return entry;
    }

    // Write a value, the stripe of the key is held
    Result store_value(const Owner &owner, const Key &key, const std::string &id, const std::string &value, Tier tier, int64_t expires_at, Entry &entry)
    {
        int64_t size = static_cast<int64_t>(id.size() + value.size()) + (tier == Tier::Memory ? ansekai::cache::kEntryOverhead : ansekai::cache::kDiskOverhead);
        uint64_t object = kNoObject;
        std::vector<uint64_t> objects;

        if (tier == Tier::Disk)
        {
            object = next_object++;

            tsunagi::Loop &loop = thread_loop();
            auto written = wait_for<kura::ObjectInfo>(loop, [&](kura::Callback<kura::ObjectInfo> done)
            {
                store->put_bytes(loop, kBucket, object_name(object), value, {.content_type = "application/json", .metadata = {}}, std::move(done));
            });

            if (!written)
            {
                short_of_room = written.error() == kura::Error::NoSpace;
                std::cerr << "cache write failed: " << kura::describe(written.error()) << std::endl;
                return Result::Failed;
            }
        }

        // What is above a limit that got smaller goes a few keys at a time, the write itself only makes room for its own value
        int64_t cap = std::min(owner.disk, std::max<int64_t>(owner.disk_room, 0));

        if (tier == Tier::Disk)
        {
            ansekai::cache::shrink_account(owner.account, cap);

            if (owner.game_disk >= 0)
            {
                ansekai::cache::shrink_game(key.game, owner.game_disk);
            }
        }

        Result result = Result::Done;

        {
            std::lock_guard lock(mutex);
            Item *item = find(id, objects);
            Account &account = accounts[owner.account];

            account.guarantee = owner.memory;

            if (item == nullptr && !key.player.empty())
            {
                fit_player(id.substr(0, id.size() - key.name.size()), objects);
            }

            int64_t old = item != nullptr && item->tier == tier ? item->size : 0;
            int64_t old_memory = item != nullptr ? memory_of(*item) : 0;
            int64_t memory = tier == Tier::Memory ? size : static_cast<int64_t>(id.size()) + ansekai::cache::kIndexOverhead;

            // On disk the game keeps to its own limit first, then the account to the plan and to its free cloud saves
            bool fits = (tier == Tier::Memory || ((owner.game_disk < 0 || fit_game(key.game, size - old, owner.game_disk, item, objects)) &&
                                                  fit_disk(account, size - old, cap, item, objects))) &&
                        fit_memory(account, memory - old_memory, item, objects);

            if (!fits)
            {
                result = Result::Full;

                if (object != kNoObject)
                {
                    objects.push_back(object);
                }
            }
            else
            {
                // A key that moves to the other tier starts again there
                if (item != nullptr && item->tier != tier)
                {
                    unlink(item, objects);
                    item = nullptr;
                }

                if (item == nullptr)
                {
                    item = make_item(owner, key, id, tier);
                }
                else
                {
                    count(*item, -1);
                    touch(*item);

                    if (item->object != kNoObject)
                    {
                        objects.push_back(item->object);
                    }
                }

                item->size = size;
                std::string(tier == Tier::Memory ? std::string_view(value) : "").swap(item->value); // An assignment could keep the memory of a longer one
                item->object = object;
                count(*item, 1);
                set_expiry(*item, expires_at);
                entry = entry_of(*item, value);
            }
        }

        forget(objects);

        return result;
    }

    int64_t expiry_of(int64_t ttl_seconds)
    {
        return ttl_seconds > 0 ? now_ms() + ttl_seconds * 1000 : 0;
    }
} // namespace

/**
 * Open the store of the disk part
 */
void ansekai::cache::open(const std::string &path, int64_t memory_budget)
{
    budget = memory_budget;

    // A cache doesn't live through a restart: the files of the store the last run left go at once, removing its keys one by one would take as long as it is big
    std::error_code error;

    for (const char *folder : {"data", "log"})
    {
        for (const auto &entry : std::filesystem::directory_iterator(std::filesystem::path(path) / folder, error))
        {
            if (entry.is_regular_file(error) && (entry.path().extension() == ".seg" || entry.path().extension() == ".log"))
            {
                std::filesystem::remove(entry.path(), error);
            }
        }
    }

    std::filesystem::remove(std::filesystem::path(path) / "snapshot", error);
    std::filesystem::remove(std::filesystem::path(path) / "snapshot.tmp", error);

    tsunagi::Loop loop({.entries = 64});

    auto opened = wait_for<std::shared_ptr<kura::Store>>(loop, [&path, &loop](kura::Callback<std::shared_ptr<kura::Store>> done)
    {
        kura::Store::open(loop, {.path = path, .segment_size = kSegmentSize}, std::move(done));
    });

    if (!opened)
    {
        throw std::runtime_error(std::string("the cache store can't open: ") + kura::describe(opened.error()));
    }

    if (!std::ranges::contains((*opened)->buckets(), std::string(kBucket)))
    {
        auto made = wait_for<void>(loop, [&opened, &loop](kura::DoneCallback done) { (*opened)->create_bucket(loop, kBucket, std::move(done)); });

        if (!made)
        {
            throw std::runtime_error(std::string("the cache store can't make its bucket: ") + kura::describe(made.error()));
        }
    }

    store = std::move(*opened);
}

/**
 * Is the text a good tier name
 */
std::optional<Tier> ansekai::cache::tier_named(std::string_view name)
{
    if (name == "memory")
    {
        return Tier::Memory;
    }

    if (name == "disk")
    {
        return Tier::Disk;
    }

    return std::nullopt;
}

/**
 * Get the name of a tier
 */
const char *ansekai::cache::tier_name(Tier tier)
{
    return tier == Tier::Memory ? "memory" : "disk";
}

/**
 * Get a value
 */
std::optional<Entry> ansekai::cache::get(const Key &key)
{
    return read(id_of(key));
}

/**
 * Write a value
 */
Result ansekai::cache::set(const Owner &owner, const Key &key, const Write &write, Entry &entry)
{
    std::string id = id_of(key);
    std::lock_guard writing(stripe_of(id));

    if (write.only_new)
    {
        std::vector<uint64_t> objects;
        bool there;

        {
            std::lock_guard lock(mutex);
            there = find(id, objects) != nullptr;
        }

        forget(objects);

        if (there)
        {
            return Result::Exists;
        }
    }

    Result result = store_value(owner, key, id, write.value, write.tier, expiry_of(write.ttl_seconds), entry);

    if (result == Result::Done)
    {
        ansekai::rooms::watch::cache_changed(key.game, key.player, key.name, write.value);
    }

    return result;
}

/**
 * Add to a number in one step
 */
Result ansekai::cache::increment(const Owner &owner, const Key &key, double amount, const Write &write, Entry &entry)
{
    std::string id = id_of(key);
    std::lock_guard writing(stripe_of(id));
    auto current = read(id);
    json value = 0;

    if (current)
    {
        value = ansekai::core::parse_json(current->value);

        if (!value.is_number())
        {
            return Result::NotANumber;
        }
    }

    // Whole numbers stay whole, like a counter of Player Data
    if (value.is_number_integer() && std::trunc(amount) == amount && std::abs(amount) < 9e15 && std::abs(value.get<double>()) < 9e15)
    {
        value = value.get<int64_t>() + static_cast<int64_t>(amount);
    }
    else
    {
        double sum = value.get<double>() + amount;

        if (!std::isfinite(sum))
        {
            return Result::NotANumber;
        }

        value = sum;
    }

    // A key that is there keeps its tier and its end, unless the write names a new end
    Tier tier = current ? current->tier : write.tier;
    int64_t expires_at = write.ttl_seconds > 0 ? expiry_of(write.ttl_seconds) : current ? current->expires_at : 0;

    Result result = store_value(owner, key, id, value.dump(), tier, expires_at, entry);

    if (result == Result::Done)
    {
        ansekai::rooms::watch::cache_changed(key.game, key.player, key.name, value.dump());
    }

    return result;
}

/**
 * Delete a value
 */
bool ansekai::cache::remove(const Key &key)
{
    std::string id = id_of(key);
    std::lock_guard writing(stripe_of(id));
    std::vector<uint64_t> objects;
    bool there = false;

    {
        std::lock_guard lock(mutex);

        if (Item *item = find(id, objects))
        {
            unlink(item, objects);
            there = true;
        }
    }

    forget(objects);

    if (there)
    {
        ansekai::rooms::watch::cache_changed(key.game, key.player, key.name, std::nullopt);
    }

    return there;
}

namespace
{
    // Take keys out one after the other while there is a next one. Everyone else has a turn in between, and the disk works after the lock
    void take_out(const std::function<Item *()> &next)
    {
        for (bool more = true; more;)
        {
            std::vector<uint64_t> objects;

            {
                std::lock_guard lock(mutex);

                for (std::size_t done = 0; more && done < kAtOnce; done++)
                {
                    Item *item = next();

                    more = item != nullptr;

                    if (more)
                    {
                        unlink(item, objects);
                    }
                }
            }

            throw_away(std::move(objects));
        }
    }
} // namespace

/**
 * Forget every key of a game
 */
void ansekai::cache::drop_game(const std::string &game)
{
    int64_t left = game_usage(game).keys; // The ones it has now, a game that goes on writing doesn't keep this here

    take_out([&game, &left]() -> Item *
    {
        auto found = games.find(game);

        if (found == games.end() || left-- <= 0)
        {
            return nullptr;
        }

        Orders &orders = found->second.orders;

        Item *item = oldest(orders.memory, nullptr);

        return item != nullptr ? item : oldest(orders.disk, nullptr);
    });
}

/**
 * Forget every key of a player
 */
void ansekai::cache::drop_player(const std::string &game, const std::string &player)
{
    std::string start = id_of({game, player, ""});

    take_out([&start]() -> Item *
    {
        auto found = players.find(start);

        return found != players.end() ? found->second.back() : nullptr;
    });
}

/**
 * What a game keeps in the cache
 */
Usage ansekai::cache::game_usage(const std::string &game)
{
    std::lock_guard lock(mutex);
    auto found = games.find(game);

    return found != games.end() ? found->second.usage : Usage{};
}

/**
 * Drop the oldest keys of a game on disk until it fits
 */
void ansekai::cache::shrink_game(const std::string &game, int64_t disk_bytes)
{
    take_out([&game, disk_bytes]() -> Item *
    {
        auto found = games.find(game);

        return found != games.end() && found->second.usage.disk > disk_bytes ? oldest(found->second.orders.disk, nullptr) : nullptr;
    });
}

/**
 * Drop the oldest keys of an account on disk until it fits
 */
void ansekai::cache::shrink_account(const std::string &account, int64_t disk_bytes)
{
    take_out([&account, disk_bytes]() -> Item *
    {
        auto found = accounts.find(account);

        return found != accounts.end() && found->second.disk > disk_bytes ? oldest(found->second.orders.disk, nullptr) : nullptr;
    });
}

/**
 * What an account keeps on disk here
 */
int64_t ansekai::cache::disk_bytes(const std::string &account)
{
    std::lock_guard lock(mutex);
    auto found = accounts.find(account);

    return found != accounts.end() ? found->second.disk : 0;
}

/**
 * Drop keys of the account on disk until the bytes are free
 */
bool ansekai::cache::make_room(const std::string &account, int64_t bytes)
{
    int64_t freed = 0;

    take_out([&account, &freed, bytes]() -> Item *
    {
        auto found = accounts.find(account);
        Item *item = found != accounts.end() && freed < bytes ? oldest(found->second.orders.disk, nullptr) : nullptr;

        freed += item != nullptr ? item->size : 0;

        return item;
    });

    return freed >= bytes;
}

/**
 * The memory of this server that every cache shares
 */
Usage ansekai::cache::node_usage()
{
    std::lock_guard lock(mutex);

    return node;
}

int64_t ansekai::cache::memory_budget()
{
    return budget;
}

bool ansekai::cache::keeps_promises()
{
    return now_ms() - broke_promise_at > std::chrono::milliseconds(kBrokenFor).count();
}

namespace
{
    // Keys that ran out go, and accounts that keep nothing here anymore
    void sweep()
    {
        int64_t now = now_ms();

        take_out([now]() -> Item * { return !expiries.empty() && expiries.begin()->first <= now ? expiries.begin()->second : nullptr; });

        std::lock_guard lock(mutex);

        std::erase_if(accounts, [](const auto &entry)
        {
            const Account &account = entry.second;

            return account.orders.memory.empty() && account.orders.disk.empty();
        });
    }

    // A key that is written over and over leaves its old bytes behind every time
    bool mostly_dead()
    {
        kura::Stats stats = store->stats();

        return stats.disk_bytes > 2 * stats.bytes + kDeadBytes;
    }

    void compact()
    {
        short_of_room = false;

        tsunagi::Loop &loop = thread_loop();
        auto compacted = wait_for<kura::CompactResult>(loop, [&loop](kura::Callback<kura::CompactResult> done) { store->compact(loop, kCompactBelow, std::move(done)); });

        if (!compacted)
        {
            std::cerr << "cache compaction failed: " << kura::describe(compacted.error()) << std::endl;
        }
    }
} // namespace

/**
 * Look after the store on the current thread until the stop
 */
void ansekai::cache::run(std::stop_token stop)
{
    std::unique_lock lock(garbage_mutex);
    auto swept = std::chrono::steady_clock::now();
    auto compacted = swept;

    while (!stop.stop_requested())
    {
        garbage_there.wait_for(lock, stop, kSweepPeriod, [] { return !garbage.empty(); });

        auto objects = std::exchange(garbage, {});

        lock.unlock();

        try
        {
            delete_objects(objects);

            if (store && std::chrono::steady_clock::now() - swept >= kSweepPeriod)
            {
                swept = std::chrono::steady_clock::now();
                sweep();

                if (auto since = swept - compacted; since >= kCompactPeriod || (since >= kCompactPause && (short_of_room || mostly_dead())))
                {
                    compact();
                    compacted = std::chrono::steady_clock::now();
                }
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "looking after the cache failed: " << error.what() << std::endl;
        }

        lock.lock();
    }
}
