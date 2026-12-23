#include "ansekai/cache/cache.hpp"

#include "ansekai/core/disk.hpp"
#include "ansekai/rooms/watch.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iostream>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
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
constexpr std::size_t kSweepBatch = 10000;
constexpr int kCompactEvery = 120; // Sweeps, like the store of the files
constexpr double kCompactBelow = 0.5;

namespace
{
    struct Item;

    using Order = std::list<Item *>;
    using Expiries = std::multimap<int64_t, Item *>;

    struct Item
    {
        std::string id;
        std::string game;
        std::string account;
        std::string name;
        Tier tier = Tier::Memory;
        std::string value;  // Only in memory
        std::string object; // Only on disk, every write gets a new one so a late delete never hits a newer value
        int64_t size = 0;
        int64_t expires_at = 0;
        Order::iterator order;
        Expiries::iterator expiry;
    };

    struct Account
    {
        int64_t memory = 0;
        int64_t disk = 0;
        int64_t guarantee = 0; // From the plan, the last write tells it
        Order disk_order;      // Newest first
    };

    std::mutex mutex; // Never held while the disk works
    std::unordered_map<std::string, std::unique_ptr<Item>> items;
    Order memory_order; // Newest first, every account together
    Expiries expiries;
    std::unordered_map<std::string, Account> accounts;
    std::unordered_map<std::string, Usage> games;
    Usage node;
    int64_t budget = 0;

    std::shared_ptr<kura::Store> store;
    std::atomic<uint64_t> next_object = 0;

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
        Account &account = accounts[item.account];
        Usage &game = games[item.game];

        (item.tier == Tier::Memory ? account.memory : account.disk) += sign * item.size;
        (item.tier == Tier::Memory ? game.memory : game.disk) += sign * item.size;
        (item.tier == Tier::Memory ? node.memory : node.disk) += sign * item.size;
        game.keys += sign;
        node.keys += sign;
    }

    Order &order_of(const Item &item)
    {
        return item.tier == Tier::Memory ? memory_order : accounts[item.account].disk_order;
    }

    // Take an item out of everything, the object of a disk item is left to the caller to delete after the lock
    void unlink(Item *item, std::vector<std::string> &objects)
    {
        count(*item, -1);
        order_of(*item).erase(item->order);

        if (item->expiry != expiries.end())
        {
            expiries.erase(item->expiry);
        }

        if (!item->object.empty())
        {
            objects.push_back(item->object);
        }

        if (Usage &game = games[item->game]; game.keys == 0)
        {
            games.erase(item->game);
        }

        std::string id = item->id; // Erasing frees the item, its id can't be the argument

        items.erase(id);
    }

    void forget(const std::vector<std::string> &objects)
    {
        if (!store)
        {
            return;
        }

        tsunagi::Loop &loop = thread_loop();

        for (const std::string &object : objects)
        {
            // A delete that fails leaves garbage until the next start, the key is already gone
            if (auto removed = wait_for<void>(loop, [&](kura::DoneCallback done) { store->remove(loop, kBucket, object, std::move(done)); }); !removed)
            {
                std::cerr << "cache delete failed: " << kura::describe(removed.error()) << std::endl;
            }
        }
    }

    // Find a key that is still alive, one that ran out goes now
    Item *find(const std::string &id, std::vector<std::string> &objects)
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
        Order &order = order_of(item);

        order.splice(order.begin(), order, item.order);
    }

    // Free memory for a write: only keys above the part of their account go, the oldest first
    bool fit_memory(int64_t grow, const Item *keep)
    {
        while (grow > 0 && node.memory + grow > budget)
        {
            Item *victim = nullptr;

            for (auto item = memory_order.rbegin(); item != memory_order.rend(); ++item)
            {
                const Account &account = accounts[(*item)->account];

                if (*item != keep && account.memory > account.guarantee)
                {
                    victim = *item;
                    break;
                }
            }

            if (victim == nullptr)
            {
                return false;
            }

            std::vector<std::string> none;

            unlink(victim, none);
        }

        return true;
    }

    // Free disk for a write inside the account, the oldest keys first
    bool fit_disk(Account &account, int64_t grow, int64_t cap, const Item *keep, std::vector<std::string> &objects)
    {
        while (grow > 0 && account.disk + grow > cap)
        {
            auto victim = std::find_if(account.disk_order.rbegin(), account.disk_order.rend(), [keep](const Item *item) { return item != keep; });

            if (victim == account.disk_order.rend())
            {
                return false;
            }

            unlink(*victim, objects);
        }

        return true;
    }

    // Free disk for a write inside the game, the oldest keys of that game first
    bool fit_game(Account &account, const std::string &game, int64_t grow, int64_t cap, const Item *keep, std::vector<std::string> &objects)
    {
        while (grow > 0 && games[game].disk + grow > cap)
        {
            auto victim = std::find_if(account.disk_order.rbegin(), account.disk_order.rend(), [&game, keep](const Item *item) { return item != keep && item->game == game; });

            if (victim == account.disk_order.rend())
            {
                return false;
            }

            unlink(*victim, objects);
        }

        return true;
    }

    Item *make_item(const Owner &owner, const Key &key, const std::string &id, Tier tier)
    {
        auto item = std::make_unique<Item>();
        Item *raw = item.get();

        raw->id = id;
        raw->game = key.game;
        raw->account = owner.account;
        raw->name = key.name;
        raw->tier = tier;
        raw->expiry = expiries.end();

        Order &order = order_of(*raw);

        order.push_front(raw);
        raw->order = order.begin();
        items.emplace(id, std::move(item));

        return raw;
    }

    Entry entry_of(const Item &item, const std::string &value)
    {
        return {item.name, value, item.tier, item.expires_at};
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
        std::vector<std::string> objects;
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
                object = item->object;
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
        int64_t size = static_cast<int64_t>(id.size() + value.size()) + ansekai::cache::kEntryOverhead;
        std::string object;
        std::vector<std::string> objects;

        if (tier == Tier::Disk)
        {
            object = "o" + std::to_string(next_object++);

            tsunagi::Loop &loop = thread_loop();
            auto written = wait_for<kura::ObjectInfo>(loop, [&](kura::Callback<kura::ObjectInfo> done)
            {
                store->put_bytes(loop, kBucket, object, value, {.content_type = "application/json", .metadata = {}}, std::move(done));
            });

            if (!written)
            {
                std::cerr << "cache write failed: " << kura::describe(written.error()) << std::endl;
                return Result::Failed;
            }
        }

        Result result = Result::Done;

        {
            std::lock_guard lock(mutex);
            Item *item = find(id, objects);
            Account &account = accounts[owner.account];

            account.guarantee = owner.memory;

            int64_t old = item != nullptr && item->tier == tier ? item->size : 0;

            // On disk the game keeps to its own limit first, then the account to the plan and to its free cloud saves
            bool fits = tier == Tier::Memory ? fit_memory(size - old, item)
                                             : (owner.game_disk < 0 || fit_game(account, key.game, size - old, owner.game_disk, item, objects)) &&
                                                   fit_disk(account, size - old, std::min(owner.disk, std::max<int64_t>(owner.disk_room, 0)), item, objects);

            if (!fits)
            {
                result = Result::Full;

                if (!object.empty())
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

                    if (!item->object.empty())
                    {
                        objects.push_back(item->object);
                    }
                }

                item->size = size;
                item->value = tier == Tier::Memory ? value : "";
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
        kura::Store::open(loop, {.path = path}, std::move(done));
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
        std::vector<std::string> objects;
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
        value = json::parse(current->value, nullptr, false);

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
    std::vector<std::string> objects;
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

/**
 * Forget every key of a game
 */
void ansekai::cache::drop_game(const std::string &game)
{
    std::vector<std::string> objects;

    {
        std::lock_guard lock(mutex);

        if (!games.contains(game))
        {
            return;
        }

        std::vector<Item *> doomed;

        for (const auto &[id, item] : items)
        {
            if (item->game == game)
            {
                doomed.push_back(item.get());
            }
        }

        for (Item *item : doomed)
        {
            unlink(item, objects);
        }
    }

    forget(objects);
}

/**
 * What a game keeps in the cache
 */
Usage ansekai::cache::game_usage(const std::string &game)
{
    std::lock_guard lock(mutex);
    auto found = games.find(game);

    return found != games.end() ? found->second : Usage{};
}

/**
 * Drop the oldest keys of a game on disk until it fits
 */
void ansekai::cache::shrink_game(const std::string &game, int64_t disk_bytes)
{
    std::vector<std::string> objects;

    {
        std::lock_guard lock(mutex);

        while (games.contains(game) && games[game].disk > disk_bytes)
        {
            // The oldest of this game: every account keeps its own order, the game lives in one of them
            Item *victim = nullptr;

            for (auto &[name, account] : accounts)
            {
                auto found = std::find_if(account.disk_order.rbegin(), account.disk_order.rend(), [&game](const Item *item) { return item->game == game; });

                if (found != account.disk_order.rend())
                {
                    victim = *found;
                    break;
                }
            }

            if (victim == nullptr)
            {
                break;
            }

            unlink(victim, objects);
        }
    }

    forget(objects);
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
    std::vector<std::string> objects;
    bool done;

    {
        std::lock_guard lock(mutex);
        auto found = accounts.find(account);

        if (found == accounts.end())
        {
            return bytes <= 0;
        }

        int64_t start = found->second.disk;

        while (start - found->second.disk < bytes && !found->second.disk_order.empty())
        {
            unlink(found->second.disk_order.back(), objects);
        }

        done = start - found->second.disk >= bytes;
    }

    forget(objects);

    return done;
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

/**
 * Forget keys that ran out
 */
void ansekai::cache::sweep()
{
    static int sweeps = 0;

    if (!store)
    {
        return;
    }

    std::vector<std::string> objects;

    {
        std::lock_guard lock(mutex);
        int64_t now = now_ms();

        for (std::size_t done = 0; done < kSweepBatch && !expiries.empty() && expiries.begin()->first <= now; done++)
        {
            unlink(expiries.begin()->second, objects);
        }
    }

    forget(objects);

    if (++sweeps % kCompactEvery == 0)
    {
        tsunagi::Loop &loop = thread_loop();
        auto compacted = wait_for<kura::CompactResult>(loop, [&loop](kura::Callback<kura::CompactResult> done) { store->compact(loop, kCompactBelow, std::move(done)); });

        if (!compacted)
        {
            std::cerr << "cache compaction failed: " << kura::describe(compacted.error()) << std::endl;
        }
    }
}
