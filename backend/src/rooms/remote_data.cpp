#include "ansekai/rooms/remote_data.hpp"

#include "ansekai/rooms/network.hpp"

#include <algorithm>
#include <chrono>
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

        std::mutex trip; // One trip to the home at a time, so writes arrive in their order
    };

    std::mutex games_mutex;
    std::map<std::string, std::shared_ptr<Game>> games;

    std::shared_ptr<Game> game_of(const std::string &home, const std::string &game_id)
    {
        std::scoped_lock lock(games_mutex);
        auto &game = games[game_id];

        if (!game)
        {
            game = std::make_shared<Game>();
            game->id = game_id;
        }

        game->home = home;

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

    // One trip to the home: the writes that wait, then a call that wants its answer, then the copies that need reading again
    // Gives the answer of the call, an error when the home didn't take the trip; writes stay in line for the next trip then
    json trip(Game &game, const std::optional<json> &call, bool refresh)
    {
        std::scoped_lock trip_lock(game.trip);
        json writes = json::array();
        json reads = json::array();
        std::vector<std::string> read_keys;
        uint64_t last = 0;
        uint64_t arrived_before = 0;

        {
            std::scoped_lock lock(game.mutex);

            for (const Write &write : game.waiting)
            {
                if (writes.size() >= kMaxBatch)
                {
                    break;
                }

                writes.push_back({{"room", write.room}, {"module", write.module}, {"name", write.name}, {"arguments", write.arguments}});
                last = write.number;
            }

            arrived_before = game.arrived;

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

        if (writes.empty() && !call && reads.empty())
        {
            return json::object();
        }

        json body = {{"game", game.id}, {"writes", writes}, {"reads", reads}};

        if (call)
        {
            body["call"] = *call;
        }

        auto answer = ansekai::rooms::network::call(game.home, "/api/network/rooms/batch", body);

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

        return answer->value("answer", json::object());
    }
} // namespace

/**
 * Run a call of a room on the home of its game
 */
Answer ansekai::rooms::remote_data::call(const std::string &home, const std::string &game_id, const std::string &room_id, const std::string &module, const std::string &name,
                                         const json &arguments)
{
    auto game = game_of(home, game_id);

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
        json answer = trip(*game, json{{"room", room_id}, {"module", module}, {"name", name}, {"arguments", arguments}}, false);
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

        Write write{game->next_number++, room_id, module, name, arguments};

        apply(*game, write);
        game->waiting.push_back(std::move(write));

        return {*now, 0};
    }

    // Anything else needs the answer of the home, the writes before it go along so it sees them
    auto start = Clock::now();
    json answer = trip(*game, json{{"room", room_id}, {"module", module}, {"name", name}, {"arguments", arguments}}, false);

    return {answer, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count()};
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

                return entry.second->waiting.empty() && entry.second->copies.empty();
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

                {
                    std::scoped_lock game_lock(game->mutex);

                    refresh = !game->copies.empty() && Clock::now() - game->refreshed_at >= kFresh;
                    writes = !game->waiting.empty();
                }

                if (refresh || writes)
                {
                    trip(*game, std::nullopt, refresh);
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "copies of rooms failed: " << error.what() << std::endl;
            }
        }
    }
}
