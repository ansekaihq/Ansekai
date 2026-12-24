#include "ansekai/rooms/remote_data.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/data/leases.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/site/alerts.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <format>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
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
constexpr std::chrono::seconds kPushedFresh(2);      // The home sends changes of the Realtime Database, its copies are read again only to be safe
constexpr std::chrono::seconds kForgetAfter(30);     // A copy nobody read for this long is dropped
constexpr std::size_t kMaxCopies = 4096;             // Copies of one game, the least read ones go first
constexpr std::size_t kMaxWaiting = 10000;           // Writes of one game that wait for the home, more means the home is far behind
constexpr std::size_t kMaxBatch = 512;               // Calls in one trip, as many as the home takes
constexpr std::chrono::seconds kRenewEvery(10);      // Leases of players live 30 seconds on the home, renewed long before
constexpr std::chrono::seconds kRefusedFor(60);      // A home may refuse the writes of its rooms for this long before they are given up
constexpr std::chrono::seconds kRefusedPause(1);     // Between two regular trips meanwhile, a home in trouble isn't asked all the time
constexpr std::chrono::seconds kFlushFor(30);        // At the stop: systemd waits 90 seconds, the rooms and the last beats had their part before
constexpr int64_t kFailedTrips = 3;                  // In a minute, a home that doesn't answer rests between them
constexpr unsigned kTripThreads = 16;                // Regular trips at once,
constexpr unsigned kTripsToHome = 3;                 // and to one home: one that is slow or gone holds up only its own games
constexpr std::chrono::seconds kIdleLease(30);       // Data of a player no room touched for this long goes back home
constexpr std::chrono::seconds kCooldown(1);         // After the home took the data back, the rooms reach it over the network for a while
constexpr int64_t kMaxHeldBytes = 256 * 1000 * 1000; // Data of players this server holds for all games, more players are reached over the network

constexpr const char *kNobody = "00000000-0000-0000-0000-000000000000"; // What an id that is none becomes
constexpr const char *kNoAnswer = "the home of the game didn't answer";

namespace
{
    struct Copy
    {
        json answer;
        Clock::time_point read_at;
        uint64_t written = 0; // The last write of this server that touched it, an answer of the home from before that write arrived is older
        int64_t revision = 0; // Of the Realtime Database of the game when the copy was made, a change the home sends is newer only above it
        Clock::time_point pulled_at{};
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

    // Trips since the last report, for the log
    std::atomic<int64_t> trips{0};
    std::atomic<int64_t> failed_trips{0};
    std::atomic<int64_t> slowest_trip{0}; // Milliseconds

    std::atomic<int64_t> given_up{0};     // Writes a home refused for too long

    // A whole number of an answer, or what stands in for it
    int64_t whole(const json &answer, const char *name, int64_t otherwise)
    {
        auto field = answer.find(name);

        return field != answer.end() && field->is_number_integer() ? field->get<int64_t>() : otherwise;
    }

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

        // Calls that wait for the answer of the home, many leave in one trip
        struct Asked
        {
            json call;
            std::shared_ptr<std::promise<json>> answer;
        };

        std::deque<Asked> asked;
        std::deque<Asked> leases; // Data of players to take, many in one trip
        std::map<std::string, Clock::time_point> revoked; // Leases the home took back before their answer arrived here, by token
        int64_t space = -1;                                // Bytes the account may still save as the home said with the last lease, -1 before one
        std::map<std::string, std::pair<int, Clock::time_point>> taken; // How often the home took the data of a player back lately
        std::vector<std::string> releasing;                // Leases to give back, they go with the trip that carries the last writes
        std::optional<Clock::time_point> refused_since;    // The home answers but takes no trips since then
        Clock::time_point pause_until{};                   // The regular trips wait until then after a refusal
        std::atomic<bool> working = false;                 // A thread makes the regular trip of this game

        std::mutex trip; // One trip to the home at a time, so writes arrive in their order
    };

    std::mutex games_mutex;
    std::map<std::string, std::shared_ptr<Game>> games; // By the home and the game, a member that says it is the home of a game shares nothing with the real one

    std::string game_key(const std::string &home, const std::string &game_id)
    {
        return home + "\n" + game_id;
    }

    std::shared_ptr<Game> game_of(const std::string &home, const std::string &game_id)
    {
        std::scoped_lock lock(games_mutex);
        auto &game = games[game_key(home, game_id)];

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

                json read = ansekai::core::parse_json(key.substr(key.find(' ') + 1));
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

    std::map<std::string, Held>::iterator drop_held(Game &game, std::map<std::string, Held>::iterator held);

    // One trip to the home: the changes and writes that wait, then a lease, a call that wants its answer, the copies that need reading again
    // and the leases to keep. Gives the answer of the home, an error when it didn't take the trip; writes stay in line for the next trip then
    json trip(Game &game, json extra, bool refresh)
    {
        std::scoped_lock trip_lock(game.trip);
        std::vector<std::shared_ptr<std::promise<json>>> promises;
        std::vector<std::shared_ptr<std::promise<json>>> lease_promises;
        json calls = json::array();
        json leases = json::array();
        json changes = json::array();
        json writes = json::array();
        json reads = json::array();
        std::vector<std::string> read_keys;
        std::vector<std::string> released;
        uint64_t last = 0;
        uint64_t arrived_before = 0;

        // Each call that waited gets its answer, or the error of the trip
        auto settle = [&promises, &lease_promises](const json &answers, const json &granted, const json &error)
        {
            for (std::size_t index = 0; index < promises.size(); index++)
            {
                promises[index]->set_value(answers.is_array() && index < answers.size() ? answers[index] : json{{"error", error}});
            }

            for (std::size_t index = 0; index < lease_promises.size(); index++)
            {
                lease_promises[index]->set_value(granted.is_array() && index < granted.size() ? granted[index] : json(nullptr));
            }
        };

        // A home that didn't answer the last trips rests for a moment: the calls hear it at once, the writes stay in line
        if (!ansekai::network::homes::may_ask(game.home))
        {
            {
                std::scoped_lock lock(game.mutex);

                for (auto &asked : std::exchange(game.asked, {}))
                {
                    promises.push_back(std::move(asked.answer));
                }

                for (auto &lease : std::exchange(game.leases, {}))
                {
                    lease_promises.push_back(std::move(lease.answer));
                }
            }

            settle(nullptr, nullptr, kNoAnswer);

            return {{"error", kNoAnswer}};
        }

        {
            std::scoped_lock lock(game.mutex);

            // What one trip carries: a call over HTTP, the way that is left when the others fail, takes the least
            std::size_t bytes = 0;
            auto fits = [&bytes](const json &entry)
            {
                std::size_t size = ansekai::core::text_size(entry);
                bool first = bytes == 0;

                bytes += size;

                return first || bytes <= ansekai::rooms::network::kMaxCallList;
            };

            for (const Write &write : game.waiting)
            {
                if (changes.size() + writes.size() >= kMaxBatch || !fits(write.arguments))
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

            while (!game.asked.empty() && calls.size() < kMaxBatch && fits(game.asked.front().call))
            {
                calls.push_back(std::move(game.asked.front().call));
                promises.push_back(std::move(game.asked.front().answer));
                game.asked.pop_front();
            }

            // A lease goes only after every write made before it, the home must not see one of those after it lent the data
            bool all_writes = changes.size() + writes.size() == game.waiting.size();

            // The other way around too: once a lease is given back the home takes no change of it
            if (all_writes && !game.releasing.empty())
            {
                released = std::exchange(game.releasing, {});
                extra["renew"]["release"] = released;
                extra["renew"]["keep"] = extra["renew"].value("keep", json::array());
            }

            // Nor with the ones that go back: the home grants before it releases, the same lease would come here and end there
            while (all_writes && released.empty() && !game.leases.empty() && leases.size() < kMaxBatch)
            {
                leases.push_back(std::move(game.leases.front().call));
                lease_promises.push_back(std::move(game.leases.front().answer));
                game.leases.pop_front();
            }

            if (refresh)
            {
                auto now = Clock::now();

                std::erase_if(game.copies, [now](const auto &entry) { return now - entry.second.read_at > kForgetAfter; });

                for (auto &[key, copy] : game.copies)
                {
                    if (read_keys.size() >= kMaxBatch)
                    {
                        break;
                    }

                    // The home sends what changes, a copy is read again only to be safe
                    if (now - copy.pulled_at < kPushedFresh)
                    {
                        continue;
                    }

                    copy.pulled_at = now;

                    std::size_t dot = key.find('.');
                    std::size_t space = key.find(' ');

                    reads.push_back({{"module", key.substr(0, dot)}, {"name", key.substr(dot + 1, space - dot - 1)}, {"arguments", json::parse(key.substr(space + 1))}});
                    read_keys.push_back(key);
                }

                game.refreshed_at = now;
            }
        }

        if (changes.empty() && writes.empty() && extra.empty() && reads.empty() && calls.empty() && leases.empty())
        {
            return json::object();
        }

        extra["game"] = game.id;
        extra["changes"] = changes;
        extra["writes"] = writes;
        extra["reads"] = reads;
        extra["calls"] = calls;
        extra["leases"] = leases;

        auto sent_at = Clock::now();
        auto answer = ansekai::rooms::network::call(game.home, "/api/network/rooms/batch", extra);
        int64_t took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - sent_at).count();

        ansekai::network::homes::asked(game.home, answer || answer.error().status != 0);
        trips++;
        failed_trips += answer ? 0 : 1;

        for (int64_t slowest = slowest_trip.load(); took > slowest && !slowest_trip.compare_exchange_weak(slowest, took);)
        {
        }

        if (!answer)
        {
            json error = answer.error().body.is_object() && answer.error().body.contains("error") ? answer.error().body["error"] : json(kNoAnswer);

            settle(nullptr, nullptr, error);

            std::scoped_lock lock(game.mutex);

            // Nobody knows whether the home heard of them, twice does no harm
            game.releasing.insert(game.releasing.end(), released.begin(), released.end());

            // One that didn't answer, is busy or has no database now gets them next time. One that refuses them may be about to change its mind: keys that are
            // new, clocks that drifted, an error of a moment; after a while it won't, and they are given up
            if (answer.error().status == 0 || answer.error().status == 503)
            {
                game.refused_since.reset();
                game.pause_until = Clock::now() + (answer.error().status == 503 ? kRefusedPause : Clock::duration::zero());
            }
            else
            {
                game.pause_until = Clock::now() + kRefusedPause;

                if (!game.refused_since)
                {
                    game.refused_since = Clock::now();
                    std::cerr << "the server " << game.home << " refuses the writes of rooms of the game " << game.id << " with " << answer.error().status << ", they wait" << std::endl;
                }

                if (Clock::now() - *game.refused_since > kRefusedFor)
                {
                    auto dropped = std::erase_if(game.waiting, [last](const Write &write) { return write.number <= last; });

                    game.arrived = std::max(game.arrived, last);

                    if (dropped > 0)
                    {
                        std::cerr << "the server " << game.home << " refuses the writes of rooms of the game " << game.id << " with " << answer.error().status << ", " << dropped
                                  << " of them are given up" << std::endl;
                        given_up += static_cast<int64_t>(dropped);
                    }
                }
            }

            return {{"error", error}};
        }

        settle(answer->value("answers", json::array()), answer->value("leases", json::array()), "the home of the game didn't answer the call");

        std::scoped_lock lock(game.mutex);

        game.refused_since.reset();

        // The home needed the data of these players itself, the copy here is an old one from now on
        for (const json &token : answer->value("gone", json::array()))
        {
            auto held = std::ranges::find_if(game.held, [&token](const auto &entry) { return token == entry.second.token; });

            if (held != game.held.end())
            {
                drop_held(game, held);
            }
        }

        std::erase_if(game.waiting, [last](const Write &write) { return write.number <= last; });
        std::erase_if(game.last_set, [last](const auto &entry) { return entry.second <= last; });
        std::erase_if(game.last_change, [last](const auto &entry) { return entry.second <= last; });
        game.arrived = std::max(game.arrived, last);

        const json answers = answer->value("reads", json::array());

        // The home read these after the writes of this trip, a copy written to since then waits for the next trip
        for (std::size_t index = 0; index < read_keys.size() && answers.is_array() && index < answers.size(); index++)
        {
            auto copy = game.copies.find(read_keys[index]);

            int64_t revision = whole(*answer, read_keys[index].starts_with("realtime.") ? "revision" : "stamp", 0);

            // A change the home sent since may be newer than this read
            if (copy != game.copies.end() && copy->second.written <= std::max(last, arrived_before) && answers[index].is_object() && !answers[index].contains("error") &&
                revision >= copy->second.revision)
            {
                copy->second.answer = answers[index];
                copy->second.revision = revision;
            }
        }

        return *answer;
    }

    // A call in line for the next trip, its answer comes with that trip; the caller holds the mutex
    std::shared_future<json> ask_later_locked(Game &game, json call)
    {
        auto answer = std::make_shared<std::promise<json>>();
        std::shared_future<json> future = answer->get_future().share();

        game.asked.push_back({std::move(call), std::move(answer)});

        return future;
    }

    std::shared_future<json> ask_later(Game &game, json call)
    {
        std::scoped_lock lock(game.mutex);

        return ask_later_locked(game, std::move(call));
    }

    json run_held(Game &game, const std::string &room, const std::string &player, Held &held, const std::string &name, const json &arguments);

    // A player has one name here, whatever letters its id came in: under two names its data would be held twice and the last one would win
    json with_plain_ids(const std::string &module, const std::string &name, json arguments)
    {
        auto plain = [](json &id)
        {
            if (id.is_string())
            {
                id = ansekai::db::id(id.get_ref<const std::string &>());
            }
        };

        if (module == "data" && !arguments.empty())
        {
            plain(arguments[0]);
        }
        else if (module == "cache" && (name == "get" || name == "delete") && arguments.size() > 1)
        {
            plain(arguments[1]);
        }
        else if (module == "cache" && arguments.size() > 2 && arguments[2].is_object() && arguments[2].contains("player"))
        {
            plain(arguments[2]["player"]);
        }

        return arguments;
    }

    // A call that waits here: it goes with the next trip, which this thread makes when no other one is on its way
    // A call on data of a player that came here meanwhile is done on it instead, in the same moment it would go in line
    json ask(Game &game, json call)
    {
        if (call.value("module", "") == "data" && call.contains("arguments") && !call["arguments"].empty() && call["arguments"][0].is_string())
        {
            std::shared_future<json> future;

            {
                std::scoped_lock lock(game.mutex);
                std::string player = call["arguments"][0].get<std::string>();

                if (auto held = game.held.find(player); held != game.held.end())
                {
                    return run_held(game, call.value("room", ""), player, held->second, call.value("name", ""), call["arguments"]);
                }

                future = ask_later_locked(game, std::move(call));
            }

            trip(game, json::object(), false);

            return future.get();
        }

        auto future = ask_later(game, std::move(call));

        trip(game, json::object(), false);

        return future.get();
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
                game.space = game.space >= 0 ? game.space + freed : game.space;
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
                double named = arguments[3].is_number() ? arguments[3].get<double>() : -1;
                int64_t version = named >= 0 && named < 9e15 ? static_cast<int64_t>(named) : -1;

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

            if (!std::isfinite(sum))
            {
                return error_of("not_a_number");
            }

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

        // The cloud saves of the plan, as far as this server knows them; the home checks again when the change arrives
        if (grown > 0 && game.space >= 0)
        {
            if (grown > game.space)
            {
                return error_of("storage_full");
            }

            game.space -= grown;
        }
        else if (grown < 0 && game.space >= 0)
        {
            game.space -= grown;
        }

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

        auto promise = std::make_shared<std::promise<json>>();
        std::shared_future<json> future = promise->get_future().share();

        {
            std::scoped_lock lock(game.mutex);

            game.leases.push_back({{{"room", room}, {"player", player}}, std::move(promise)});
        }

        trip(game, json::object(), false);

        json lease = future.get();

        if (!lease.is_object() || !lease.contains("token") || !lease["token"].is_string())
        {
            std::scoped_lock lock(game.mutex);

            game.cooldown[player] = Clock::now() + kCooldown;

            return false;
        }

        Held held;

        held.token = lease["token"].get<std::string>();
        held.used_at = Clock::now();
        held.next_change = static_cast<uint64_t>(std::max<int64_t>(whole(lease, "seq", 0), 0)) + 1; // On from what the home wrote of this lease before

        if (lease.contains("space") && lease["space"].is_number_integer())
        {
            std::scoped_lock lock(game.mutex);

            game.space = lease["space"].get<int64_t>();
        }

        // The home took it back while the answer was on its way: this lease is closed there
        {
            std::scoped_lock lock(game.mutex);

            if (game.revoked.erase(held.token) > 0)
            {
                game.cooldown[player] = Clock::now() + kCooldown;
                return false;
            }
        }

        for (const json &entry : lease.value("entries", json::array()))
        {
            if (!entry.is_object() || !entry.contains("key") || !entry["key"].is_string())
            {
                continue;
            }

            json value = entry.contains("value") ? entry["value"] : json(nullptr);
            std::string key = entry["key"].get<std::string>();

            held.bytes += size_of(key, value);
            held.entries[key] = {std::move(value), whole(entry, "version", 1)};
        }

        std::scoped_lock lock(game.mutex);

        // Changes of this server that the home doesn't have yet aren't in what it lent: they go on top, in their order,
        // each counts a version as the home will when it writes it
        for (const Write &write : game.waiting)
        {
            const json &arguments = write.arguments;
            bool change = is_change(write) && arguments.value("player", "") == player;
            bool plain = write.module == "data" && (write.name == "set" || write.name == "delete") && arguments.size() >= 2 && arguments[0] == player && arguments[1].is_string();

            if (!change && !plain)
            {
                continue;
            }

            std::string key = change ? arguments.value("key", "") : arguments[1].get<std::string>();
            bool removed = change ? arguments.value("op", "") == "delete" : write.name == "delete";
            auto entry = held.entries.find(key);

            if (entry != held.entries.end())
            {
                held.bytes -= size_of(key, entry->second.first);
            }

            if (removed)
            {
                if (entry != held.entries.end())
                {
                    held.entries.erase(entry);
                }

                continue;
            }

            json value = change ? arguments.value("value", json(nullptr)) : (arguments.size() > 2 ? arguments[2] : json(nullptr));
            int64_t version = entry != held.entries.end() ? entry->second.second + 1 : 1;

            held.bytes += size_of(key, value);
            held.entries[key] = {std::move(value), version};
        }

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
namespace
{
    // What answers without the home: held data, a copy, a write that waits in line; empty when the call needs a trip
    std::optional<json> immediate(Game &game, const std::string &room_id, const std::string &module, const std::string &name, const json &arguments)
    {
        std::scoped_lock lock(game.mutex);

        if (module == "data" && !arguments.empty() && arguments[0].is_string())
        {
            auto held = game.held.find(arguments[0].get<std::string>());

            if (held != game.held.end())
            {
                return run_held(game, room_id, arguments[0].get<std::string>(), held->second, name, arguments);
            }

            // Not held yet: the trip that takes it waits, unless the home keeps it for now
            auto cool = game.cooldown.find(arguments[0].get<std::string>());

            if (cool == game.cooldown.end() || cool->second <= Clock::now())
            {
                return std::nullopt;
            }
        }

        if (is_read(module, name))
        {
            auto copy = game.copies.find(copy_key(module, name, arguments));

            if (copy == game.copies.end())
            {
                return std::nullopt;
            }

            copy->second.read_at = Clock::now();

            return copy->second.answer;
        }

        return std::nullopt;
    }

    // The calls of rooms that wait for the home while their code goes on, a full queue makes the call wait instead
    ansekai::core::ThreadPool &waiting_pool()
    {
        static ansekai::core::ThreadPool pool(8, 1024);

        return pool;
    }

    Answer run_call(const std::string &home, const std::string &game_id, const std::string &room_id, const std::string &module, const std::string &name,
                    const json &arguments);
} // namespace

/**
 * Run a call of a room on the home of its game
 */
Answer ansekai::rooms::remote_data::call(const std::string &home, const std::string &game_id, const std::string &room_id, const std::string &module, const std::string &name,
                                         const json &asked, bool later)
{
    json arguments = with_plain_ids(module, name, asked);

    // The home would say the same, and the data of nobody is never held here
    if (module == "data" && !arguments.empty() && arguments[0] == kNobody)
    {
        return {error_of("no such player in this game"), 0, {}};
    }

    auto game = game_of(home, game_id);

    if (auto now = immediate(*game, room_id, module, name, arguments))
    {
        return {*now, 0, {}};
    }

    // A write that answers at once or a call the code can't wait for goes the usual way
    if (!later || answer_now(module, name, arguments))
    {
        return run_call(home, game_id, room_id, module, name, arguments);
    }

    // A call that only needs its answer waits in line, the next trip of this server takes it with many others
    if (!is_read(module, name) && module != "data")
    {
        return {nullptr, 0, ask_later(*game, {{"room", room_id}, {"module", module}, {"name", name}, {"arguments", arguments}})};
    }

    auto promise = std::make_shared<std::promise<json>>();
    std::shared_future<json> answer = promise->get_future().share();
    bool queued = waiting_pool().submit([promise, home, game_id, room_id, module, name, arguments]
    {
        try
        {
            promise->set_value(run_call(home, game_id, room_id, module, name, arguments).value);
        }
        catch (const std::exception &error)
        {
            promise->set_value(json{{"error", std::string("the call failed: ") + error.what()}});
        }
    });

    if (!queued)
    {
        return run_call(home, game_id, room_id, module, name, arguments);
    }

    return {nullptr, 0, answer};
}

namespace
{
Answer run_call(const std::string &home, const std::string &game_id, const std::string &room_id, const std::string &module, const std::string &name,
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
        json answer = ask(*game, {{"room", room_id}, {"module", module}, {"name", name}, {"arguments", arguments}});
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

        // The data may have come here since the check above: then the write is done on it, never sent beside it
        if (module == "data" && !arguments.empty() && arguments[0].is_string())
        {
            if (auto held = game->held.find(arguments[0].get<std::string>()); held != game->held.end())
            {
                return {run_held(*game, room_id, arguments[0].get<std::string>(), held->second, name, arguments), 0};
            }
        }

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
    json answer = ask(*game, {{"room", room_id}, {"module", module}, {"name", name}, {"arguments", arguments}});

    return {answer, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count()};
}

} // namespace

/**
 * What the copies and the waiting writes are now
 */
std::string ansekai::rooms::remote_data::report()
{
    std::size_t count = 0;
    std::size_t writes = 0;
    std::size_t calls = 0;
    std::size_t players = 0;
    std::size_t copies = 0;

    {
        std::scoped_lock lock(games_mutex);

        for (const auto &[id, game] : games)
        {
            std::scoped_lock game_lock(game->mutex);

            count++;
            writes += game->waiting.size();
            calls += game->asked.size() + game->leases.size();
            players += game->held.size();
            copies += game->copies.size();
        }
    }

    int64_t made = trips.exchange(0);
    int64_t failed = failed_trips.exchange(0);
    int64_t slowest = slowest_trip.exchange(0);

    if (int64_t writes_lost = given_up.exchange(0); writes_lost > 0)
    {
        ansekai::site::alerts::tell("Writes of rooms were given up", std::to_string(writes_lost) + " writes were refused by the servers of their games for a minute, the log names them");
    }

    // Trips that keep failing mean a home this server can't reach, its rooms wait for it
    if (failed >= kFailedTrips)
    {
        ansekai::site::alerts::raise("trips home", "Rooms can't reach the servers of their games",
                                     std::format("{} of {} trips failed in a minute, rooms of those games can't save", failed, made));
    }
    else
    {
        ansekai::site::alerts::clear("trips home");
    }

    if (count == 0 && made == 0)
    {
        return "";
    }

    return std::format("rooms of games on other servers: {} games, {} writes and {} calls waiting, {} players held in {} KB, {} copies, {} trips home in a minute, {} failed, the slowest {} ms",
                       count, writes, calls, players, (held_bytes.load() + 999) / 1000, copies, made, failed, slowest);
}

/**
 * Changes the home sent
 */
void ansekai::rooms::remote_data::changed(const std::string &home, const std::string &game_id, const json &changes)
{
    std::shared_ptr<Game> game;

    {
        std::scoped_lock lock(games_mutex);
        auto found = games.find(game_key(home, game_id));

        if (found == games.end())
        {
            return;
        }

        game = found->second;
    }

    std::scoped_lock lock(game->mutex);

    for (const json &change : changes)
    {
        // Player Data of a player not held here and keys of the Cache: the copy of the key and the list of the player
        if (change.value("kind", "realtime") != "realtime")
        {
            bool data = change.value("kind", "") == "data";
            int64_t stamp = change.value("stamp", int64_t(0));
            std::string player = change.value("player", "");
            std::string key = change.value("key", "");
            json value = change.value("deleted", false) ? json(nullptr) : change.value("value", json(nullptr));
            json get = data ? json::array({player, key}) : player.empty() ? json::array({key}) : json::array({key, player});

            auto update = [&](const std::string &copy_name, auto apply)
            {
                auto copy = game->copies.find(copy_name);

                if (copy != game->copies.end() && copy->second.revision < stamp && copy->second.written <= game->arrived)
                {
                    apply(copy->second);
                    copy->second.revision = stamp;
                }
            };

            update(copy_key(data ? "data" : "cache", "get", get), [&value](Copy &copy) { copy.answer = one_value(value); });

            if (data)
            {
                update(copy_key("data", "list", json::array({player})), [&](Copy &copy)
                {
                    if (!copy.answer.contains("values") || !copy.answer["values"].contains("1") || !copy.answer["values"]["1"].is_object())
                    {
                        return;
                    }

                    if (value.is_null())
                    {
                        copy.answer["values"]["1"].erase(key);
                    }
                    else
                    {
                        copy.answer["values"]["1"][key] = value;
                    }
                });
            }

            continue;
        }

        std::string path = change.value("path", "");
        int64_t revision = change.value("revision", int64_t(0));
        bool deleted = change.value("deleted", false);
        json value = change.value("value", json(nullptr));

        // The value of the path itself, and its place in the lists above it; a write of this server the home doesn't have yet stays
        for (auto &[key, copy] : game->copies)
        {
            if (!key.starts_with("realtime.") || copy.revision >= revision || copy.written > game->arrived)
            {
                continue;
            }

            json read = ansekai::core::parse_json(key.substr(key.find(' ') + 1));
            std::string other = read.is_array() && !read.empty() && read[0].is_string() ? read[0].get<std::string>() : "";

            if (key.starts_with("realtime.get ") && other == path)
            {
                copy.answer = one_value(deleted ? json(nullptr) : value);
                copy.revision = revision;
            }
            else if (key.starts_with("realtime.list ") && under(path, other) && copy.answer.contains("values") && copy.answer["values"].contains("1") &&
                     copy.answer["values"]["1"].is_object())
            {
                json &values = copy.answer["values"]["1"];

                if (deleted)
                {
                    values.erase(path);
                }
                else
                {
                    values[path] = value;
                }

                copy.revision = revision;
            }
        }
    }
}

/**
 * Give the home the data of a player
 */
nlohmann::json ansekai::rooms::remote_data::take(const std::string &home, const std::string &game_id, const std::string &player, const std::string &token, bool release, bool with_answer)
{
    std::shared_ptr<Game> game;

    {
        std::scoped_lock lock(games_mutex);
        auto found = games.find(game_key(home, game_id));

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

        if (game->home != home)
        {
            return json::object();
        }

        // The changes of the lease that wait, those already on their way too: the home writes each of them once. They wait here also when the rooms
        // are done with the player and the lease is about to go back
        for (const Write &write : game->waiting)
        {
            if (is_change(write) && write.arguments.value("token", "") == token)
            {
                changes.push_back(write.arguments);
            }
        }

        bool here = held != game->held.end() && held->second.token == token;

        // A lease not here yet: its answer may still be on the way, it won't be used when it comes
        if (!here && changes.empty())
        {
            game->revoked[token] = Clock::now() + std::chrono::minutes(1);
            std::erase_if(game->revoked, [](const auto &entry) { return entry.second < Clock::now(); });

            return json::object();
        }

        if (release && here)
        {
            drop_held(*game, held);
            // Data the home takes back again and again stays there longer each time, until it leaves it alone for a minute
            auto &[times, last] = game->taken[player];

            times = Clock::now() - last > std::chrono::minutes(1) ? 0 : std::min(times + 1, 5);
            last = Clock::now();
            game->cooldown[player] = Clock::now() + kCooldown * (1 << times);
        }
    }

    if (changes.empty())
    {
        return json::object();
    }

    // They stay in line here too: the home knows them when they come with the next trip, unless what it did with them was undone
    if (with_answer)
    {
        return {{"changes", changes}};
    }

    // Trips of their own, they don't wait for one on its way and the home writes the changes before it answers them
    for (const json &part : ansekai::rooms::network::parts(changes))
    {
        if (!ansekai::rooms::network::call(home, "/api/network/rooms/batch", {{"game", game_id}, {"changes", part}, {"writes", json::array()}, {"reads", json::array()}}))
        {
            return {{"error", "the home didn't take the changes"}};
        }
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
        auto found = games.find(game_key(home, game_id));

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

namespace
{
    // What a game has to do now and then: writes that wait leave, copies are read again, leases are kept or given back
    void look_after(Game &game)
    {
        bool refresh = false;
        bool writes = false;
        json extra = json::object();

        {
            std::scoped_lock game_lock(game.mutex);

            refresh = !game.copies.empty() && Clock::now() - game.refreshed_at >= kFresh;
            writes = !game.waiting.empty() || !game.asked.empty() || !game.leases.empty() || !game.releasing.empty();

            // A lease lives far longer than a pause, so its renewal waits too
            if (Clock::now() < game.pause_until)
            {
                return;
            }

            // Held data still in use stays here, the rest goes home after its last changes, which leave in the same trip before it
            if (!game.held.empty() && Clock::now() - game.renewed_at >= kRenewEvery)
            {
                json keep = json::array();

                for (auto held = game.held.begin(); held != game.held.end();)
                {
                    if (Clock::now() - held->second.used_at > kIdleLease)
                    {
                        game.releasing.push_back(held->second.token);
                        held = drop_held(game, held);
                        continue;
                    }

                    keep.push_back(held->second.token);
                    ++held;
                }

                extra["renew"] = {{"keep", keep}, {"release", json::array()}};
                game.renewed_at = Clock::now();
            }

            std::erase_if(game.cooldown, [](const auto &entry) { return entry.second < Clock::now(); });
        }

        if (!refresh && !writes && extra.empty())
        {
            return;
        }

        json answer = trip(game, extra, refresh);

        // A lease the home didn't keep is gone, the data of that player is reached over the network again
        // Only the leases this trip asked about: one taken while it was on its way is new
        if (extra.contains("renew") && answer.contains("kept") && answer["kept"].is_array())
        {
            std::scoped_lock game_lock(game.mutex);
            const json &kept = answer["kept"];
            const json &asked = extra["renew"]["keep"];

            for (auto held = game.held.begin(); held != game.held.end();)
            {
                json token = held->second.token;
                bool lost = std::ranges::find(asked, token) != asked.end() && std::ranges::find(kept, token) == kept.end();

                held = lost ? drop_held(game, held) : std::next(held);
            }
        }
    }
} // namespace

/**
 * Send waiting writes and keep copies fresh
 */
void ansekai::rooms::remote_data::run(std::stop_token stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    auto reported = Clock::now();
    ansekai::core::ThreadPool pool(kTripThreads, ansekai::core::PoolLimits{.queue = 65536, .running = kTripsToHome});

    while (!wake.wait_for(lock, stop, kRound, [] { return false; }))
    {
        std::vector<std::shared_ptr<Game>> known;

        // Once a minute what the rooms of games of other servers did here, and what this server lent to rooms elsewhere
        if (Clock::now() - reported >= std::chrono::minutes(1))
        {
            reported = Clock::now();

            try
            {
                if (auto line = report(); !line.empty())
                {
                    std::cerr << line << std::endl;
                }

                ansekai::data::leases::forget_stale(ansekai::db::thread_connection());

                if (auto line = ansekai::data::leases::report(); !line.empty())
                {
                    std::cerr << line << std::endl;
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "leases failed: " << error.what() << std::endl;
            }
        }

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

                return entry.second->waiting.empty() && entry.second->copies.empty() && entry.second->held.empty() && entry.second->asked.empty() &&
                       entry.second->leases.empty() && entry.second->releasing.empty();
            });

            for (const auto &[id, game] : games)
            {
                known.push_back(game);
            }
        }

        // The games of a home stand in line together, a trip that takes long is still the turn of its game
        for (const auto &game : known)
        {
            if (game->working.exchange(true))
            {
                continue;
            }

            bool queued = pool.submit(ansekai::core::Lane{game->home + "\n" + game->id, game->home}, [game]
            {
                try
                {
                    look_after(*game);
                }
                catch (const std::exception &error)
                {
                    std::cerr << "copies of rooms failed: " << error.what() << std::endl;
                }

                game->working = false;
            });

            if (!queued)
            {
                game->working = false;
            }
        }
    }
}

/**
 * Send what waits and give the data of players back
 */
void ansekai::rooms::remote_data::flush_all()
{
    std::map<std::string, std::vector<std::shared_ptr<Game>>> homes;
    auto until = Clock::now() + kFlushFor;

    {
        std::scoped_lock games_lock(games_mutex);

        for (const auto &[id, game] : games)
        {
            homes[game->home].push_back(game);
        }
    }

    auto give_back = [](Game &game)
    {
        std::scoped_lock game_lock(game.mutex);

        for (auto held = game.held.begin(); held != game.held.end();)
        {
            game.releasing.push_back(held->second.token);
            held = drop_held(game, held);
        }
    };
    auto done = [](const std::shared_ptr<Game> &game)
    {
        std::scoped_lock game_lock(game->mutex);

        return game->waiting.empty() && game->releasing.empty();
    };

    // Round after round over the games of a home while there is something to send. A home that doesn't take a trip, like one that starts again at this
    // moment, is asked again a little later, and a game it refuses holds up none of the others
    auto flush = [until, &give_back, &done](std::vector<std::shared_ptr<Game>> left)
    {
        for (const auto &game : left)
        {
            give_back(*game);
        }

        while (Clock::now() < until)
        {
            bool failed = false;

            std::erase_if(left, done);

            if (left.empty())
            {
                return;
            }

            for (const auto &game : left)
            {
                try
                {
                    failed = trip(*game, json::object(), false).contains("error") || failed;
                }
                catch (const std::exception &error)
                {
                    failed = true;
                    std::cerr << "the last changes of rooms didn't leave: " << error.what() << std::endl;
                }
            }

            if (failed)
            {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }

        std::erase_if(left, done);

        for (const auto &game : left)
        {
            std::cerr << "the server " << game->home << " didn't take the last writes of rooms of the game " << game->id << std::endl;
        }
    };

    std::vector<std::jthread> threads;

    for (const auto &[home, list] : homes)
    {
        threads.emplace_back([&flush, &list] { flush(list); });
    }
}
