#include "ansekai/rooms/remote_data.hpp"

#include "ansekai/data/data.hpp"
#include "ansekai/rooms/network.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

/**
 * Usings
 */
using ansekai::rooms::remote_data::Answer;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::milliseconds kRound(20);      // How often waiting writes leave, and the soonest a copy is read again
constexpr std::chrono::milliseconds kFresh(100);     // A copy is read again from the home at most this often
constexpr std::chrono::seconds kForgetAfter(30);     // A copy nobody read for this long is dropped
constexpr std::size_t kMaxCopies = 4096;             // Copies of one game, the least read ones go first
constexpr std::size_t kMaxWaiting = 10000;           // Writes of one game that wait for the home, more means the home is far behind
constexpr std::size_t kMaxBatch = 512;               // Calls in one trip, as many as the home takes
constexpr std::chrono::seconds kRenewEvery(10);      // Leases of players live 30 seconds on the home, renewed long before
constexpr std::chrono::seconds kIdleLease(30);       // Data of a player no room touched for this long goes back home
constexpr std::chrono::seconds kCooldown(1);         // After the home took the data back, the rooms reach it over the network for a while
constexpr int64_t kMaxHeldBytes = 256 * 1000 * 1000; // Data of players this server holds for all games, more players are reached over the network

namespace
{
    struct Copy
    {
        json answer;
        Clock::time_point read_at;
        uint64_t written = 0; // The last write of this server that touched it, an answer of the home from before that write arrived is older
    };

    struct Write
    {
        uint64_t number = 0;
        std::string room;
        std::string module;
        std::string name;
        json arguments;
    };

    // The data of a player this server holds while the player is in its rooms, each key with the version the home will give it too
    struct Held
    {
        std::string token;
        std::map<std::string, std::pair<json, int64_t>> entries;
        Clock::time_point used_at;
        uint64_t next_change = 1; // The home writes each change once and in order by this number
        int64_t bytes = 0;
    };

    std::atomic<int64_t> held_bytes{0};

    int64_t size_of(const std::string &key, const json &value)
    {
        return static_cast<int64_t>(key.size() + value.dump().size());
    }

    // The copies and the waiting writes of one game on this server, its rooms share them
    struct Game
    {
        std::string home;
        std::string id;

        std::mutex mutex; // Copies and writes
        std::map<std::string, Copy> copies;
        std::deque<Write> waiting;
        uint64_t next_number = 1;
        uint64_t arrived = 0; // Every write up to this number reached the home
        Clock::time_point refreshed_at{};
        std::map<std::string, Held> held;                        // By player
        std::map<std::string, Clock::time_point> cooldown;       // Players whose data the home took back lately
        Clock::time_point renewed_at = Clock::now();
        uint64_t sending_upto = 0;                               // Writes up to this number are on a trip, they don't change anymore
        std::map<std::string, uint64_t> last_change;             // The number of the change of each lease and key that waits
        std::map<std::string, uint64_t> last_set;                // The number of the realtime.set of each path that waits

        std::mutex trip; // One trip to the home at a time, so writes arrive in their order
    };

    std::mutex games_mutex;
    std::map<std::string, std::shared_ptr<Game>> games;

    std::shared_ptr<Game> game_of(const std::string &home, const std::string &game_id)
    {
        std::scoped_lock lock(games_mutex);
        auto &game = games[game_id];

        // The home of a game never changes, it is written once so a trip can read it without a lock
        if (!game)
        {
            game = std::make_shared<Game>();
            game->id = game_id;
            game->home = home;
        }

        return game;
    }

    std::string copy_key(const std::string &module, const std::string &name, const json &arguments)
    {
        return module + "." + name + " " + arguments.dump();
    }

    bool is_read(const std::string &module, const std::string &name)
    {
        return (module == "realtime" && (name == "get" || name == "list")) || (module == "data" && (name == "get" || name == "list")) || (module == "cache" && name == "get");
    }

    bool given(const json &arguments, std::size_t index)
    {
        return arguments.size() > index && !arguments[index].is_null();
    }

    // A write whose answer the code can't use: it answers at once, the home takes it a moment later
    // One with a version or onlyIfAbsent answers whether it happened, that only the home knows
    std::optional<json> answer_now(const std::string &module, const std::string &name, const json &arguments)
    {
        if (module == "realtime" && name == "set" && !given(arguments, 2))
        {
            return json{{"n", 0}, {"values", json::object()}};
        }

        if (module == "data" && name == "set" && !given(arguments, 3))
        {
            return json{{"n", 0}, {"values", json::object()}};
        }

        if (module == "cache" && name == "set" && !(given(arguments, 2) && arguments[2].is_object() && arguments[2].value("onlyIfAbsent", false)))
        {
            return json{{"n", 1}, {"values", {{"1", true}}}};
        }

        if ((module == "realtime" || module == "data" || module == "cache") && name == "delete")
        {
            return json{{"n", 1}, {"values", {{"1", true}}}};
        }

        return std::nullopt;
    }

    json one_value(const json &value)
    {
        return value.is_null() ? json{{"n", 1}, {"values", json::object()}} : json{{"n", 1}, {"values", {{"1", value}}}};
    }

    bool under(const std::string &path, const std::string &parent)
    {
        return parent.empty() || path == parent || (path.size() > parent.size() && path.starts_with(parent) && path[parent.size()] == '/');
    }

    // A write of this server shows in its copies at once, so the code reads what it wrote; the caller holds the mutex
    // Copies it changes in a way this server can't work out keep their value until the home answers after the write
    void apply(Game &game, const Write &write)
    {
        const json &arguments = write.arguments;
        bool removed = write.name == "delete";

        // The copy of a read this write settles, made when there was none so the next read doesn't wait
        auto touch = [&](const std::string &key, const json &value)
        {
            auto [copy, added] = game.copies.try_emplace(key);

            if (added)
            {
                copy->second.read_at = Clock::now();
            }

            copy->second.answer = one_value(value);
            copy->second.written = write.number;
        };

        auto change = [removed](json &values, const std::string &key, const json &value)
        {
            if (removed)
            {
                values.erase(key);
            }
            else
            {
                values[key] = value;
            }
        };

        if (write.module == "realtime" && !arguments.empty() && arguments[0].is_string())
        {
            std::string path = arguments[0].get<std::string>();

            touch(copy_key("realtime", "get", json::array({path})), removed || arguments.size() < 2 ? json(nullptr) : arguments[1]);

            for (auto &[key, copy] : game.copies)
            {
                if (!key.starts_with("realtime.") || copy.written == write.number)
                {
                    continue;
                }

                json read = json::parse(key.substr(key.find(' ') + 1), nullptr, false);
                std::string other = read.is_array() && !read.empty() && read[0].is_string() ? read[0].get<std::string>() : "";

                if (key.starts_with("realtime.list ") && under(path, other) && copy.answer.contains("values") && copy.answer["values"].contains("1"))
                {
                    json &values = copy.answer["values"]["1"];

                    if (values.is_object())
                    {
                        change(values, path, arguments.size() > 1 ? arguments[1] : json(nullptr));
                    }

                    copy.written = write.number;
                }
                else if (key.starts_with("realtime.get ") && (under(other, path) || under(path, other)))
                {
                    copy.written = write.number;
                }
            }

            return;
        }

        if (write.module == "data" && arguments.size() >= 2)
        {
            touch(copy_key("data", "get", json::array({arguments[0], arguments[1]})), removed || arguments.size() < 3 ? json(nullptr) : arguments[2]);

            auto list = game.copies.find(copy_key("data", "list", json::array({arguments[0]})));

            if (list != game.copies.end() && arguments[1].is_string() && list->second.answer.contains("values") && list->second.answer["values"].contains("1") &&
                list->second.answer["values"]["1"].is_object())
            {
                json &values = list->second.answer["values"]["1"];

                change(values, arguments[1].get<std::string>(), arguments.size() > 2 ? arguments[2] : json(nullptr));
                list->second.written = write.number;
            }

            return;
        }

        if (write.module == "cache" && !arguments.empty())
        {
            // cache.get(key) or cache.get(key, player), the player of a set comes in its options
            json player = removed ? (given(arguments, 1) ? arguments[1] : json(nullptr))
                          : given(arguments, 2) && arguments[2].is_object() ? arguments[2].value("player", json(nullptr))
                                                                            : json(nullptr);
            json read = player.is_null() ? json::array({arguments[0]}) : json::array({arguments[0], player});

            touch(copy_key("cache", "get", read), removed || arguments.size() < 2 ? json(nullptr) : arguments[1]);
        }
    }

    // Writes of held data are changes of a lease, the home takes them before the other writes
    bool is_change(const Write &write)
    {
        return write.module == "data" && write.name == "change";
    }

    // One trip to the home: the changes and writes that wait, then a lease, a call that wants its answer, the copies that need reading again
    // and the leases to keep. Gives the answer of the home, an error when it didn't take the trip; writes stay in line for the next trip then
    json trip(Game &game, json extra, bool refresh)
    {
        std::scoped_lock trip_lock(game.trip);
        json changes = json::array();
        json writes = json::array();
        json reads = json::array();
        std::vector<std::string> read_keys;
        uint64_t last = 0;
        uint64_t arrived_before = 0;

        {
            std::scoped_lock lock(game.mutex);

            for (const Write &write : game.waiting)
            {
                if (changes.size() + writes.size() >= kMaxBatch)
                {
                    break;
                }

                if (is_change(write))
                {
                    changes.push_back(write.arguments);
                }
                else
                {
                    writes.push_back({{"room", write.room}, {"module", write.module}, {"name", write.name}, {"arguments", write.arguments}});
                }

                last = write.number;
            }

            arrived_before = game.arrived;
            game.sending_upto = std::max(game.sending_upto, last);

            if (refresh)
            {
                auto now = Clock::now();

                std::erase_if(game.copies, [now](const auto &entry) { return now - entry.second.read_at > kForgetAfter; });

                for (const auto &[key, copy] : game.copies)
                {
                    if (read_keys.size() >= kMaxBatch)
                    {
                        break;
                    }

                    std::size_t dot = key.find('.');
                    std::size_t space = key.find(' ');

                    reads.push_back({{"module", key.substr(0, dot)}, {"name", key.substr(dot + 1, space - dot - 1)}, {"arguments", json::parse(key.substr(space + 1))}});
                    read_keys.push_back(key);
                }

                game.refreshed_at = now;
            }
        }

        if (changes.empty() && writes.empty() && extra.empty() && reads.empty())
        {
            return json::object();
        }

        extra["game"] = game.id;
        extra["changes"] = changes;
        extra["writes"] = writes;
        extra["reads"] = reads;

        auto answer = ansekai::rooms::network::call(game.home, "/api/network/rooms/batch", extra);

        if (!answer)
        {
            json error = answer.error().body.is_object() && answer.error().body.contains("error") ? answer.error().body["error"] : json("the home of the game didn't answer");

            // A home that refused them will refuse them again, they are dropped; one that didn't answer gets them next time
            if (answer.error().status != 0)
            {
                std::scoped_lock lock(game.mutex);

                std::erase_if(game.waiting, [last](const Write &write) { return write.number <= last; });
                game.arrived = std::max(game.arrived, last);
            }

            return {{"error", error}};
        }

        std::scoped_lock lock(game.mutex);

        std::erase_if(game.waiting, [last](const Write &write) { return write.number <= last; });
        std::erase_if(game.last_set, [last](const auto &entry) { return entry.second <= last; });
        std::erase_if(game.last_change, [last](const auto &entry) { return entry.second <= last; });
        game.arrived = std::max(game.arrived, last);

        const json answers = answer->value("reads", json::array());

        // The home read these after the writes of this trip, a copy written to since then waits for the next trip
        for (std::size_t index = 0; index < read_keys.size() && answers.is_array() && index < answers.size(); index++)
        {
            auto copy = game.copies.find(read_keys[index]);

            if (copy != game.copies.end() && copy->second.written <= std::max(last, arrived_before) && answers[index].is_object() && !answers[index].contains("error"))
            {
                copy->second.answer = answers[index];
            }
        }

        return *answer;
    }

    json error_of(const char *text)
    {
        return {{"error", text}};
    }

    // A change of held data waits in line with the other writes, the caller holds the mutex
    // A key that changes every tick sends only its last value: a change of the same key that waits and isn't on a trip yet takes the new one
    void add_change(Game &game, const std::string &room, const std::string &player, Held &held, const std::string &key, const std::optional<json> &value)
    {
        json change = {{"token", held.token}, {"seq", held.next_change++}, {"player", player}, {"key", key}, {"op", value ? "set" : "delete"}};

        if (value)
        {
            change["value"] = *value;
        }

        std::string slot = held.token + " " + key;
        auto last = game.last_change.find(slot);

        if (last != game.last_change.end() && last->second > game.sending_upto)
        {
            auto waiting = std::ranges::lower_bound(game.waiting, last->second, {}, &Write::number);

            if (waiting != game.waiting.end() && waiting->number == last->second)
            {
                waiting->arguments = std::move(change);
                return;
            }
        }

        uint64_t number = game.next_number++;

        game.waiting.push_back({number, room, "data", "change", std::move(change)});
        game.last_change[slot] = number;
    }

    // A path set every tick sends only its last value: the set of the same path that waits and isn't on a trip yet takes it,
    // unless a write of a path above or below it came between them, the home must see those in order; the caller holds the mutex
    std::optional<uint64_t> merge_set(Game &game, const Write &write)
    {
        constexpr std::size_t kMaxLook = 256;

        if (write.module != "realtime" || write.name != "set" || write.arguments.empty() || !write.arguments[0].is_string())
        {
            return std::nullopt;
        }

        std::string path = write.arguments[0].get<std::string>();
        auto last = game.last_set.find(path);

        if (last == game.last_set.end() || last->second <= game.sending_upto)
        {
            return std::nullopt;
        }

        auto earlier = std::ranges::lower_bound(game.waiting, last->second, {}, &Write::number);

        if (earlier == game.waiting.end() || earlier->number != last->second || static_cast<std::size_t>(game.waiting.end() - earlier) > kMaxLook)
        {
            return std::nullopt;
        }

        for (auto after = std::next(earlier); after != game.waiting.end(); ++after)
        {
            if (after->module == "realtime" && !after->arguments.empty() && after->arguments[0].is_string())
            {
                std::string other = after->arguments[0].get<std::string>();

                if (other != path && (under(other, path) || under(path, other)))
                {
                    return std::nullopt;
                }
            }
        }

        earlier->room = write.room;
        earlier->arguments = write.arguments;

        return earlier->number;
    }

    // Data of a player goes back to the home, the caller holds the mutex
    std::map<std::string, Held>::iterator drop_held(Game &game, std::map<std::string, Held>::iterator held)
    {
        held_bytes -= held->second.bytes;
        std::erase_if(game.last_change, [&token = held->second.token](const auto &entry) { return entry.first.starts_with(token + " "); });

        return game.held.erase(held);
    }

    // ansekai.data on held data: in memory, with the rules the home has, so the code sees no difference; the caller holds the mutex
    json run_held(Game &game, const std::string &room, const std::string &player, Held &held, const std::string &name, const json &arguments)
    {
        held.used_at = Clock::now();

        if (name == "list")
        {
            json values = json::object();

            for (const auto &[key, entry] : held.entries)
            {
                values[key] = entry.first;
            }

            return {{"n", 1}, {"values", {{"1", values}}}};
        }

        std::string key = arguments.size() > 1 && arguments[1].is_string() ? arguments[1].get<std::string>() : "";

        if (!ansekai::data::valid_key(key))
        {
            return error_of("invalid_key_name");
        }

        auto entry = held.entries.find(key);

        if (name == "get")
        {
            return entry == held.entries.end() ? json{{"n", 1}, {"values", json::object()}} : json{{"n", 1}, {"values", {{"1", entry->second.first}}}};
        }

        if (game.waiting.size() >= kMaxWaiting)
        {
            return error_of("the home of the game is too far behind, the write was dropped");
        }

        if (name == "delete")
        {
            std::optional<int64_t> version = arguments.size() > 2 && arguments[2].is_number() ? std::optional(arguments[2].get<int64_t>()) : std::nullopt;
            bool removed = entry != held.entries.end() && (!version || *version == entry->second.second);

            if (removed)
            {
                int64_t freed = size_of(key, entry->second.first);

                held.bytes -= freed;
                held_bytes -= freed;
                held.entries.erase(entry);
                add_change(game, room, player, held, key, std::nullopt);
            }

            return {{"n", 1}, {"values", {{"1", removed}}}};
        }

        json value;

        if (name == "set")
        {
            value = arguments.size() > 2 ? arguments[2] : json(nullptr);

            if (!ansekai::data::storable(value) || value.dump().size() > ansekai::data::kMaxValueSize)
            {
                return error_of("value_too_large");
            }

            if (arguments.size() > 3 && !arguments[3].is_null())
            {
                int64_t version = arguments[3].is_number() ? static_cast<int64_t>(arguments[3].get<double>()) : -1;

                if (version == 0 ? entry != held.entries.end() : entry == held.entries.end() || entry->second.second != version)
                {
                    return error_of("version_conflict");
                }
            }
        }
        else if (name == "increment")
        {
            double amount = arguments.size() > 2 && arguments[2].is_number() ? arguments[2].get<double>() : 1;

            if (!std::isfinite(amount))
            {
                return error_of("invalid_amount");
            }

            if (entry != held.entries.end() && !entry->second.first.is_number())
            {
                return error_of("not_a_number");
            }

            double sum = (entry != held.entries.end() ? entry->second.first.get<double>() : 0) + amount;

            value = sum == std::floor(sum) && std::abs(sum) < 9e15 ? json(static_cast<int64_t>(sum)) : json(sum);
        }
        else
        {
            return error_of("there is no such call");
        }

        if (entry == held.entries.end() && static_cast<int>(held.entries.size()) >= ansekai::data::kMaxKeysPerPlayer)
        {
            return error_of("too_many_keys");
        }

        int64_t version = entry == held.entries.end() ? 1 : entry->second.second + 1;
        int64_t grown = size_of(key, value) - (entry == held.entries.end() ? 0 : size_of(key, entry->second.first));

        held.bytes += grown;
        held_bytes += grown;
        held.entries[key] = {value, version};
        add_change(game, room, player, held, key, value);

        return name == "increment" ? json{{"n", 1}, {"values", {{"1", value}}}} : json{{"n", 0}, {"values", json::object()}};
    }

    // Take the data of a player from the home: one trip with the writes before it, then every call on it is here
    bool take_lease(Game &game, const std::string &room, const std::string &player)
    {
        // Past what this server holds for every game, the player is reached over the network
        if (held_bytes.load() > kMaxHeldBytes)
        {
            std::scoped_lock lock(game.mutex);

            game.cooldown[player] = Clock::now() + kCooldown;

            return false;
        }

        json answer = trip(game, {{"lease", {{"room", room}, {"player", player}}}}, false);

        if (!answer.contains("lease") || !answer["lease"].is_object() || !answer["lease"].contains("token"))
        {
            std::scoped_lock lock(game.mutex);

            game.cooldown[player] = Clock::now() + kCooldown;

            return false;
        }

        Held held;

        held.token = answer["lease"]["token"].get<std::string>();
        held.used_at = Clock::now();

        for (const json &entry : answer["lease"].value("entries", json::array()))
        {
            json value = entry.contains("value") ? entry["value"] : json(nullptr);
            std::string key = entry.value("key", "");

            held.bytes += size_of(key, value);
            held.entries[key] = {std::move(value), entry.value("version", int64_t(1))};
        }

        std::scoped_lock lock(game.mutex);

        // The same lease again, after a call that took it while this one waited: the newer entries stay
        if (auto known = game.held.find(player); known != game.held.end())
        {
            if (known->second.token == held.token)
            {
                return true;
            }

            drop_held(game, known);
        }

        held_bytes += held.bytes;
        game.held[player] = std::move(held);

        return true;
    }
} // namespace

/**
 * Run a call of a room on the home of its game
 */
Answer ansekai::rooms::remote_data::call(const std::string &home, const std::string &game_id, const std::string &room_id, const std::string &module, const std::string &name,
                                         const json &arguments)
{
    auto game = game_of(home, game_id);

    // The data of a player in a room here is held here: the first call takes it from the home, every call after it answers at once
    if (module == "data" && !arguments.empty() && arguments[0].is_string())
    {
        std::string player = arguments[0].get<std::string>();
        bool taken = false;
        int64_t waited = 0;

        {
            std::scoped_lock lock(game->mutex);
            auto held = game->held.find(player);

            if (held != game->held.end())
            {
                return {run_held(*game, room_id, player, held->second, name, arguments), 0};
            }

            auto cool = game->cooldown.find(player);

            taken = cool != game->cooldown.end() && cool->second > Clock::now();
        }

        if (!taken)
        {
            auto start = Clock::now();

            if (take_lease(*game, room_id, player))
            {
                waited = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();

                std::scoped_lock lock(game->mutex);
                auto held = game->held.find(player);

                if (held != game->held.end())
                {
                    return {run_held(*game, room_id, player, held->second, name, arguments), waited};
                }
            }
        }
    }

    if (is_read(module, name))
    {
        std::string key = copy_key(module, name, arguments);

        {
            std::scoped_lock lock(game->mutex);
            auto copy = game->copies.find(key);

            if (copy != game->copies.end())
            {
                copy->second.read_at = Clock::now();
                return {copy->second.answer, 0};
            }
        }

        // The first read of a key waits for the home once, the copy answers every read after it
        auto start = Clock::now();
        json reply = trip(*game, {{"call", {{"room", room_id}, {"module", module}, {"name", name}, {"arguments", arguments}}}}, false);
        json answer = reply.contains("error") ? reply : reply.value("answer", json::object());
        int64_t waited = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();

        if (answer.is_object() && !answer.contains("error"))
        {
            std::scoped_lock lock(game->mutex);

            if (game->copies.size() >= kMaxCopies)
            {
                auto oldest = std::ranges::min_element(game->copies, {}, [](const auto &entry) { return entry.second.read_at; });

                game->copies.erase(oldest);
            }

            auto [copy, added] = game->copies.try_emplace(key);

            // A write of this server that came meanwhile is newer than the answer
            if (added || copy->second.written <= game->arrived)
            {
                copy->second.answer = answer;
            }

            copy->second.read_at = Clock::now();

            return {copy->second.answer, waited};
        }

        return {answer, waited};
    }

    if (auto now = answer_now(module, name, arguments))
    {
        std::scoped_lock lock(game->mutex);

        if (game->waiting.size() >= kMaxWaiting)
        {
            return {{{"error", "the home of the game is too far behind, the write was dropped"}}, 0};
        }

        Write write{0, room_id, module, name, arguments};

        // A merged set keeps the place of the one it joined, the copies count from that number
        if (auto merged = merge_set(*game, write))
        {
            write.number = *merged;
            apply(*game, write);

            return {*now, 0};
        }

        write.number = game->next_number++;
        apply(*game, write);

        if (module == "realtime" && name == "set" && arguments[0].is_string())
        {
            game->last_set[arguments[0].get<std::string>()] = write.number;
        }

        game->waiting.push_back(std::move(write));

        return {*now, 0};
    }

    // Anything else needs the answer of the home, the writes before it go along so it sees them
    auto start = Clock::now();
    json reply = trip(*game, {{"call", {{"room", room_id}, {"module", module}, {"name", name}, {"arguments", arguments}}}}, false);

    return {reply.contains("error") ? reply : reply.value("answer", json::object()), std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count()};
}

/**
 * Give the home the data of a player
 */
nlohmann::json ansekai::rooms::remote_data::take(const std::string &home, const std::string &game_id, const std::string &player, const std::string &token, bool release)
{
    std::shared_ptr<Game> game;

    {
        std::scoped_lock lock(games_mutex);
        auto found = games.find(game_id);

        if (found == games.end())
        {
            return json::object();
        }

        game = found->second;
    }

    json changes = json::array();

    {
        std::scoped_lock lock(game->mutex);
        auto held = game->held.find(player);

        if (held == game->held.end() || held->second.token != token || game->home != home)
        {
            return json::object();
        }

        // The changes of the player that wait, those already on their way too: the home writes each of them once
        for (const Write &write : game->waiting)
        {
            if (is_change(write) && write.arguments.value("player", "") == player)
            {
                changes.push_back(write.arguments);
            }
        }

        if (release)
        {
            drop_held(*game, held);
            game->cooldown[player] = Clock::now() + kCooldown;
        }
    }

    if (changes.empty())
    {
        return json::object();
    }

    // A trip of its own, it doesn't wait for one on its way and the home writes the changes before it answers this
    auto answer = ansekai::rooms::network::call(home, "/api/network/rooms/batch", {{"game", game_id}, {"changes", changes}, {"writes", json::array()}, {"reads", json::array()}});

    if (!answer)
    {
        return {{"error", "the home didn't take the changes"}};
    }

    return json::object();
}

/**
 * A write of the home on held data
 */
nlohmann::json ansekai::rooms::remote_data::apply(const std::string &home, const std::string &game_id, const std::string &player, const std::string &token,
                                                  const std::string &name, const json &arguments)
{
    std::shared_ptr<Game> game;

    {
        std::scoped_lock lock(games_mutex);
        auto found = games.find(game_id);

        if (found == games.end())
        {
            return json::object();
        }

        game = found->second;
    }

    std::scoped_lock lock(game->mutex);
    auto held = game->held.find(player);

    if (held == game->held.end() || held->second.token != token || game->home != home || (name != "set" && name != "delete" && name != "increment"))
    {
        return json::object();
    }

    json answer = run_held(*game, "", player, held->second, name, arguments);
    std::string key = arguments.size() > 1 && arguments[1].is_string() ? arguments[1].get<std::string>() : "";
    auto entry = held->second.entries.find(key);

    return {{"answer", answer}, {"value", entry != held->second.entries.end() ? entry->second.first : json(nullptr)},
            {"version", entry != held->second.entries.end() ? entry->second.second : 0}};
}

/**
 * Send waiting writes and keep copies fresh
 */
void ansekai::rooms::remote_data::run(std::stop_token stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);

    while (!wake.wait_for(lock, stop, kRound, [] { return false; }))
    {
        std::vector<std::shared_ptr<Game>> known;

        {
            std::scoped_lock games_lock(games_mutex);

            // A game whose rooms all left this server has nothing waiting and nobody reading
            // Only one nobody holds: a room in the middle of a call could put a write into a game that is gone
            std::erase_if(games, [](const auto &entry)
            {
                if (entry.second.use_count() > 1)
                {
                    return false;
                }

                std::scoped_lock game_lock(entry.second->mutex);

                return entry.second->waiting.empty() && entry.second->copies.empty() && entry.second->held.empty();
            });

            for (const auto &[id, game] : games)
            {
                known.push_back(game);
            }
        }

        for (const auto &game : known)
        {
            try
            {
                bool refresh = false;
                bool writes = false;
                json extra = json::object();

                {
                    std::scoped_lock game_lock(game->mutex);

                    refresh = !game->copies.empty() && Clock::now() - game->refreshed_at >= kFresh;
                    writes = !game->waiting.empty();

                    // Held data still in use stays here, the rest goes home after its last changes, which leave in the same trip before it
                    if (!game->held.empty() && Clock::now() - game->renewed_at >= kRenewEvery)
                    {
                        json keep = json::array();
                        json release = json::array();

                        for (auto held = game->held.begin(); held != game->held.end();)
                        {
                            if (Clock::now() - held->second.used_at > kIdleLease)
                            {
                                release.push_back(held->second.token);
                                held = drop_held(*game, held);
                                continue;
                            }

                            keep.push_back(held->second.token);
                            ++held;
                        }

                        extra["renew"] = {{"keep", keep}, {"release", release}};
                        game->renewed_at = Clock::now();
                    }

                    std::erase_if(game->cooldown, [](const auto &entry) { return entry.second < Clock::now(); });
                }

                if (refresh || writes || !extra.empty())
                {
                    json answer = trip(*game, extra, refresh);

                    // A lease the home didn't keep is gone, the data of that player is reached over the network again
                    if (extra.contains("renew") && answer.contains("kept"))
                    {
                        std::scoped_lock game_lock(game->mutex);
                        const json &kept = answer["kept"];

                        for (auto held = game->held.begin(); held != game->held.end();)
                        {
                            held = std::ranges::find(kept, json(held->second.token)) == kept.end() ? drop_held(*game, held) : std::next(held);
                        }
                    }
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "copies of rooms failed: " << error.what() << std::endl;
            }
        }
    }
}
