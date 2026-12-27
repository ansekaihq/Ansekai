#include "ansekai/rooms/remote_data.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/data/leases.hpp"
#include "ansekai/game_mail/order.hpp"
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
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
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
constexpr std::size_t kMaxCalls = 4096;              // Calls of one game that wait for an answer of the home
constexpr int64_t kMaxWaitingBytes = 32'000'000;     // Memory of the writes and calls of one game that wait,
constexpr int64_t kMaxCopyBytes = 32'000'000;        // of its copies,
constexpr int64_t kMaxHeldOfGame = 128'000'000;      // and of the data of its players held here
constexpr int64_t kMaxBytes = 512'000'000;           // Waiting writes and copies of all games: above it each game keeps
constexpr int64_t kShareOfGame = 1'000'000;          // this much, a few that fill the memory take nothing from the others
constexpr std::size_t kMaxBatch = 512;               // Calls in one trip, as many as the home takes
constexpr std::size_t kLeastTrip = 16 * 1024;        // A trip that is too long for its home gets shorter, down to this
constexpr std::size_t kLeastBatch = 16;              // and to this many entries: around a small one stands more than there is in it
constexpr std::size_t kCallsBeside = 64;             // Of them for calls that wait while there are many writes,
constexpr std::size_t kBytesBeside = 100 * 1024;     // and their part of the bytes of the trip
constexpr std::chrono::seconds kCallWait(10);        // A call without an answer for this long fails, however far behind the home is
constexpr std::chrono::seconds kRenewEvery(10);      // Leases of players live 30 seconds on the home, renewed long before
constexpr std::chrono::seconds kRefusedFor(60);      // A home may refuse the writes of its rooms for this long before they are given up
constexpr std::chrono::seconds kRefusedPause(1);     // Between two regular trips meanwhile, a home in trouble isn't asked all the time
constexpr std::chrono::milliseconds kPartPause(500); // The same after a trip whose writes were done in part
constexpr std::chrono::seconds kFlushFor(30);        // At the stop: systemd waits 90 seconds, the rooms and the last beats had their part before
constexpr int64_t kFailedTrips = 3;                  // In a minute, a home that doesn't answer rests between them
constexpr unsigned kTripThreads = 16;                // Regular trips at once,
constexpr unsigned kTripsToHome = 3;                 // and to one home: one that is slow or gone holds up only its own games
constexpr unsigned kSlowTripThreads = 16;            // Games whose trips take long make them here, as many at once to each home, and leave those places to the others
constexpr std::chrono::seconds kSlowTrip(2);         // A trip that took this long makes a game one of them, until one is quick again
constexpr int kUnansweredTrips = 3;                  // Trips of a game that got no answer in a row before it rests,
constexpr std::chrono::seconds kRestFor(10);         // for this long at most, and after that a single one is enough
constexpr std::chrono::seconds kIdleLease(30);       // Data of a player no room touched for this long goes back home
constexpr std::chrono::seconds kCooldown(1);         // After the home took the data back, the rooms reach it over the network for a while
constexpr int64_t kMaxHeldBytes = 512'000'000;       // Data of players this server holds for all games, more players are reached over the network
constexpr std::size_t kMaxRevoked = 10000;           // Leases of one game the home took back before they were here

constexpr const char *kNobody = "00000000-0000-0000-0000-000000000000"; // What an id that is none becomes
constexpr const char *kNoAnswer = "the home of the game didn't answer";
constexpr const char *kFarBehind = "the home of the game is too far behind, the write was dropped";
constexpr const char *kTooManyCalls = "too many calls wait for the home of the game";
constexpr const char *kTooMuchHeld = "the rooms of the game hold too much data of players on this server";

namespace
{
    struct Copy
    {
        json answer;
        Clock::time_point read_at;
        uint64_t written = 0; // The last write of this server that touched it, an answer of the home from before that write arrived is older
        int64_t revision = 0; // Of the Realtime Database of the game when the copy was made, a change the home sends is newer only above it
        Clock::time_point pulled_at{};
        int64_t bytes = 0;
    };

    struct Write
    {
        uint64_t number = 0;
        std::string room;
        std::string module;
        std::string name;
        json arguments;
        std::size_t text = 0; // Bytes of the arguments on a trip,
        int64_t bytes = 0;    // and here
    };

    // A call of a room and who hears its answer. That happens once, without the mutex of the game, and comes with an error when there is no answer
    struct Call
    {
        std::string room;
        std::string module;
        std::string name;
        json arguments;
        std::function<void(json)> done;
        Clock::time_point until;
        uint64_t after = 0;    // The writes made before it, the home sees those first
        std::size_t text = 0;  // Bytes of its arguments on a trip,
        int64_t bytes = 0;     // and here
    };

    // The data of a player on its way here, with the calls on it that wait
    struct Coming
    {
        std::string room;
        bool asked = false; // The home hears it with the trip that is on its way
        Clock::time_point until;
        std::vector<Call> calls;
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
    std::atomic<int64_t> kept_bytes{0}; // Waiting writes and calls and copies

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

    // Bytes an entry of the cloud saves counts for the plan
    int64_t size_of(const std::string &key, const json &value)
    {
        return static_cast<int64_t>(key.size() + ansekai::core::text_size(value));
    }

    // Memory a value takes, about. Its text says little: a list of small numbers takes eight times that, and an object more
    int64_t memory_of(const json &value)
    {
        constexpr int64_t kEntry = 96; // Of an object, beside its key and its value

        int64_t bytes = sizeof(json);

        if (value.is_string())
        {
            bytes += static_cast<int64_t>(sizeof(std::string) + value.get_ref<const std::string &>().size());
        }
        else if (value.is_array())
        {
            bytes += sizeof(json::array_t);

            for (const json &item : value)
            {
                bytes += memory_of(item);
            }
        }
        else if (value.is_object())
        {
            bytes += sizeof(json::object_t);

            for (const auto &[key, item] : value.items())
            {
                bytes += kEntry + static_cast<int64_t>(key.size()) + memory_of(item);
            }
        }

        return bytes;
    }

    // The same for an entry of a list or of the data of a player
    int64_t memory_of(const std::string &key, const json &value)
    {
        constexpr int64_t kEntry = 96;

        return kEntry + static_cast<int64_t>(key.size()) + memory_of(value);
    }

    // A lease that goes back to the home
    struct Released
    {
        std::string token;
        std::string player;
    };

    // The copies and the waiting writes of one game on this server, its rooms share them
    struct Game
    {
        std::string home;
        std::string id;
        std::string name = ansekai::auth::random_token(8); // Tells the home whose numbers these are, a server that starts again counts from one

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
        int64_t waiting_bytes = 0;                               // Memory of the writes and the calls that wait,
        int64_t copy_bytes = 0;                                  // of the copies
        int64_t held_bytes = 0;                                  // and of the held data

        std::deque<Call> asked;               // Calls that wait for the answer of the home, many leave in one trip
        std::map<std::string, Coming> coming; // Data of players to take, by player
        std::deque<std::string> next_coming;  // The ones no trip asked for yet, in their order
        std::map<std::string, Clock::time_point> revoked; // Leases the home took back before their answer arrived here, by token
        int64_t space = -1;                                // Bytes the account may still save as the home said with the last lease, -1 before one
        std::map<std::string, std::pair<int, Clock::time_point>> taken; // How often the home took the data of a player back lately
        std::vector<Released> releasing;                   // Leases to give back, each goes with the trip that carries its last changes
        std::optional<Clock::time_point> refused_since;    // The home answers but takes no trips since then
        Clock::time_point pause_until{};                   // The regular trips wait until then after a refusal
        std::size_t most = ansekai::rooms::network::kMaxCallList; // Bytes one trip carries,
        std::size_t batch = kMaxBatch;                            // and entries, less of both for a home that found one too long
        int unanswered = 0;                                // Trips in a row the home had and didn't answer,
        std::optional<Clock::time_point> rested_at;        // the game rests from then on after a few of them, until the home answers anybody
        std::atomic<bool> slow = false;                    // Its last trip took long
        std::atomic<bool> working = false;                 // A thread makes the regular trip of this game

        std::timed_mutex trip; // One trip to the home at a time, so writes arrive in their order
        uint64_t trips = 0;    // Under the mutex above
    };

    // The caller holds the mutex of the game for the ones below
    void count_waiting(Game &game, int64_t bytes)
    {
        game.waiting_bytes += bytes;
        kept_bytes += bytes;
    }

    void count_copies(Game &game, int64_t bytes)
    {
        game.copy_bytes += bytes;
        kept_bytes += bytes;
    }

    void count_held(Game &game, Held &held, int64_t bytes)
    {
        held.bytes += bytes;
        game.held_bytes += bytes;
        held_bytes += bytes;
    }

    // Is there room for more that waits for the home
    bool has_place(const Game &game, int64_t bytes)
    {
        return bytes <= 0 || game.waiting_bytes + bytes <= (kept_bytes.load() + bytes <= kMaxBytes ? kMaxWaitingBytes : kShareOfGame);
    }

    // May the game hold the data of one more player here
    bool may_hold(const Game &game)
    {
        return game.held_bytes < (held_bytes.load() < kMaxHeldBytes ? kMaxHeldOfGame : kShareOfGame);
    }

    void set_answer(Game &game, Copy &copy, json answer)
    {
        int64_t bytes = memory_of(answer);

        count_copies(game, bytes - copy.bytes);
        copy.bytes = bytes;
        copy.answer = std::move(answer);
    }

    // The least read copies go when there are too many or they take too much, a quarter at once so this isn't done for each new one
    void trim_copies(Game &game)
    {
        int64_t most = kept_bytes.load() <= kMaxBytes ? kMaxCopyBytes : kShareOfGame;

        if (game.copies.size() <= kMaxCopies && game.copy_bytes <= most)
        {
            return;
        }

        std::vector<std::map<std::string, Copy>::iterator> oldest;

        for (auto copy = game.copies.begin(); copy != game.copies.end(); ++copy)
        {
            oldest.push_back(copy);
        }

        std::ranges::sort(oldest, {}, [](const auto &copy) { return copy->second.read_at; });

        for (const auto &copy : oldest)
        {
            if (game.copies.size() <= kMaxCopies / 4 * 3 && game.copy_bytes <= most / 4 * 3)
            {
                return;
            }

            count_copies(game, -copy->second.bytes);
            game.copies.erase(copy);
        }
    }

    // Put an entry into a list that a copy has, or take it out without a value
    void put_in_list(Game &game, Copy &copy, const std::string &key, const json *value)
    {
        json &values = copy.answer["values"]["1"];
        auto before = values.find(key);
        int64_t bytes = (value != nullptr ? memory_of(key, *value) : 0) - (before != values.end() ? memory_of(key, *before) : 0);

        count_copies(game, bytes);
        copy.bytes += bytes;

        if (value != nullptr)
        {
            values[key] = *value;
        }
        else
        {
            values.erase(key);
        }
    }

    // A thread that waits for the next round of the trips wakes it, the others have their round soon enough
    std::mutex round_mutex;
    std::condition_variable_any next_round;
    bool wanted = false;

    void hurry()
    {
        {
            std::scoped_lock lock(round_mutex);

            wanted = true;
        }

        next_round.notify_one();
    }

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
        return module + "." + name + " " + arguments.dump(-1, ' ', false, json::error_handler_t::replace);
    }

    // Is it a copy of Player Data of this player, by its key
    bool is_copy_of(const std::string &key, const std::string &player)
    {
        if (!key.starts_with("data."))
        {
            return false;
        }

        json arguments = ansekai::core::parse_json(std::string_view(key).substr(key.find(' ') + 1));

        return arguments.is_array() && !arguments.empty() && arguments[0].is_string() && arguments[0].get_ref<const std::string &>() == player;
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

            set_answer(game, copy->second, one_value(value));
            copy->second.written = write.number;
        };

        json value = arguments.size() > (write.module == "data" ? 2 : 1) ? arguments[write.module == "data" ? 2 : 1] : json(nullptr);

        if (write.module == "realtime" && !arguments.empty() && arguments[0].is_string())
        {
            std::string path = arguments[0].get<std::string>();

            touch(copy_key("realtime", "get", json::array({path})), removed ? json(nullptr) : value);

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
                    if (copy.answer["values"]["1"].is_object())
                    {
                        put_in_list(game, copy, path, removed ? nullptr : &value);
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
            touch(copy_key("data", "get", json::array({arguments[0], arguments[1]})), removed ? json(nullptr) : value);

            auto list = game.copies.find(copy_key("data", "list", json::array({arguments[0]})));

            if (list != game.copies.end() && arguments[1].is_string() && list->second.answer.contains("values") && list->second.answer["values"].contains("1") &&
                list->second.answer["values"]["1"].is_object())
            {
                put_in_list(game, list->second, arguments[1].get<std::string>(), removed ? nullptr : &value);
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

            touch(copy_key("cache", "get", read), removed ? json(nullptr) : value);
        }
    }

    // Writes of held data are changes of a lease, the home takes them before the other writes
    bool is_change(const Write &write)
    {
        return write.module == "data" && write.name == "change";
    }

    // The player a write of Player Data is about, empty for the others and for changes
    std::string player_of(const Write &write)
    {
        return write.module == "data" && write.name != "change" && !write.arguments.empty() && write.arguments[0].is_string() ? write.arguments[0].get<std::string>() : "";
    }

    // The home has every write up to this number, or never takes them. Gives how many that were; the caller holds the mutex
    std::size_t forget_writes(Game &game, uint64_t last)
    {
        std::size_t gone = 0;

        while (!game.waiting.empty() && game.waiting.front().number <= last)
        {
            count_waiting(game, -game.waiting.front().bytes);
            game.waiting.pop_front();
            gone++;
        }

        std::erase_if(game.last_set, [last](const auto &entry) { return entry.second <= last; });
        std::erase_if(game.last_change, [last](const auto &entry) { return entry.second <= last; });
        game.arrived = std::max(game.arrived, last);

        return gone;
    }

    std::map<std::string, Held>::iterator drop_held(Game &game, std::map<std::string, Held>::iterator held);
    std::vector<std::pair<Call, json>> arrive(Game &game, const std::string &player, const json &lease);

    json error_of(const char *text)
    {
        return {{"error", text}};
    }

    // What the code that made the calls hears, without the mutex: its answer may make the next call
    void tell(std::vector<std::pair<Call, json>> answers)
    {
        for (auto &[call, answer] : answers)
        {
            try
            {
                call.done(std::move(answer));
            }
            catch (const std::exception &error)
            {
                std::cerr << "the answer of a call of a room was lost: " << error.what() << std::endl;
            }
        }
    }

    // Every call in line, for a home that takes no trips now; the caller holds the mutex. Data on its way with a trip is left to that trip
    std::vector<std::pair<Call, json>> take_calls(Game &game, const json &error)
    {
        std::vector<std::pair<Call, json>> calls;

        for (Call &call : std::exchange(game.asked, {}))
        {
            count_waiting(game, -call.bytes);
            calls.emplace_back(std::move(call), error);
        }

        for (const std::string &player : std::exchange(game.next_coming, {}))
        {
            auto coming = game.coming.find(player);

            for (Call &call : coming->second.calls)
            {
                count_waiting(game, -call.bytes);
                calls.emplace_back(std::move(call), error);
            }

            game.coming.erase(coming);
        }

        return calls;
    }

    // Calls that waited too long fail, whatever the trips do. The ones on a trip are over with that
    void give_up_late(Game &game)
    {
        std::vector<std::pair<Call, json>> late;

        {
            std::scoped_lock lock(game.mutex);
            auto now = Clock::now();

            while (!game.asked.empty() && game.asked.front().until < now)
            {
                count_waiting(game, -game.asked.front().bytes);
                late.emplace_back(std::move(game.asked.front()), error_of(kNoAnswer));
                game.asked.pop_front();
            }

            while (!game.next_coming.empty() && game.coming.at(game.next_coming.front()).until < now)
            {
                auto coming = game.coming.find(game.next_coming.front());

                for (Call &call : coming->second.calls)
                {
                    count_waiting(game, -call.bytes);
                    late.emplace_back(std::move(call), error_of(kNoAnswer));
                }

                game.coming.erase(coming);
                game.next_coming.pop_front();
            }
        }

        tell(std::move(late));
    }

    // The calls of a trip: each gets its answer, and an error when the trip ends in any other way
    struct Aboard
    {
        Game &game;
        std::vector<Call> calls;
        std::vector<std::string> players = {}; // Whose data the trip asks for

        explicit Aboard(Game &given) : game(given)
        {
        }

        Aboard(const Aboard &) = delete;
        Aboard &operator=(const Aboard &) = delete;

        ~Aboard()
        {
            fail(kNoAnswer);
        }

        void fail(const json &error)
        {
            std::vector<std::pair<Call, json>> answers;

            for (Call &call : std::exchange(calls, {}))
            {
                answers.emplace_back(std::move(call), json{{"error", error}});
            }

            {
                std::scoped_lock lock(game.mutex);

                for (const std::string &player : std::exchange(players, {}))
                {
                    auto coming = game.coming.find(player);

                    if (coming == game.coming.end())
                    {
                        continue;
                    }

                    for (Call &call : coming->second.calls)
                    {
                        count_waiting(game, -call.bytes);
                        answers.emplace_back(std::move(call), json{{"error", error}});
                    }

                    // The home didn't keep the data, it said nothing: the next call asks for it again and not for each value over the network
                    game.coming.erase(coming);
                }
            }

            tell(std::move(answers));
        }
    };

    // Games whose last trip a home had and didn't answer, since it answered anybody. One game alone can keep a home busy with its own work: that says
    // nothing about the home for the others, so each of them counts once
    std::mutex unanswered_mutex;
    std::map<std::string, std::set<std::string>> unanswered_of; // By home

    // Tell the breaker of the home how a trip of a game went
    void tell_home(const Game &game, bool answered, bool arrived)
    {
        bool counts = true;

        {
            std::scoped_lock lock(unanswered_mutex);

            if (answered)
            {
                unanswered_of.erase(game.home);
            }
            else if (arrived)
            {
                counts = unanswered_of[game.home].insert(game.id).second;
            }
        }

        if (counts)
        {
            ansekai::network::homes::asked(game.home, answered);
        }
    }

    // One trip to the home: the changes and writes that wait, then the calls that want their answer, the data of players to take, the copies that need
    // reading again and the leases to keep. Gives the answer of the home, an error when it didn't take the trip; writes stay in line for the next trip then
    json trip(Game &game, json extra, bool refresh, Clock::time_point until)
    {
        std::unique_lock trip_lock(game.trip, until);

        if (!trip_lock)
        {
            return error_of(kNoAnswer);
        }

        Aboard aboard(game);
        json calls = json::array();
        json leases = json::array();
        json changes = json::array();
        json writes = json::array();
        json reads = json::array();
        std::vector<std::string> read_keys;
        std::vector<Released> released;
        uint64_t last = 0;
        uint64_t arrived_before = 0;

        // A home that didn't answer the last trips rests for a moment: the calls hear it at once, the writes stay in line
        bool rests = !ansekai::network::homes::may_ask(game.home);

        if (!rests)
        {
            std::scoped_lock lock(game.mutex);

            // The beats go on meanwhile: the first one that is answered says that the home is back, and what waited goes at once
            rests = game.rested_at && Clock::now() - *game.rested_at < kRestFor && !ansekai::network::homes::answered_since(game.home, *game.rested_at);
        }

        if (rests)
        {
            std::vector<std::pair<Call, json>> waiting;

            {
                std::scoped_lock lock(game.mutex);

                waiting = take_calls(game, error_of(kNoAnswer));
            }

            tell(std::move(waiting));

            return error_of(kNoAnswer);
        }

        {
            std::scoped_lock lock(game.mutex);

            // What one trip carries: a call over HTTP, the way that is left when the others fail, takes the least. An entry bigger than that goes alone
            const std::size_t most = game.most;
            const std::size_t batch = game.batch;

            // Code that writes without a pause fills every trip. A call whose writes left before has a place beside them, a big one goes without them
            bool ready = !game.asked.empty() && (game.waiting.empty() || game.asked.front().after < game.waiting.front().number);
            std::size_t beside = ready ? std::min(std::max(game.asked.front().text, std::min(kBytesBeside, most / 4)), most) : 0;
            std::size_t bytes = 0;
            std::set<std::string> plain; // Players with a write among the others in this trip
            auto next = game.waiting.begin();

            for (; next != game.waiting.end(); ++next)
            {
                bool change = is_change(*next);
                bool fits = bytes + next->text <= most - beside || (bytes == 0 && !ready);
                std::string player = change ? next->arguments.value("player", "") : player_of(*next);

                // The home takes the changes of a trip before the other writes: one made after another write of the same player waits for the next trip
                if (!fits || changes.size() + writes.size() >= batch - (ready ? std::min(kCallsBeside, batch / 4) : 0) || (change && plain.contains(player)))
                {
                    break;
                }

                bytes += next->text;

                if (change)
                {
                    changes.push_back(next->arguments);
                }
                else
                {
                    writes.push_back({{"room", next->room}, {"module", next->module}, {"name", next->name}, {"arguments", next->arguments}, {"number", next->number}});

                    if (!player.empty())
                    {
                        plain.insert(player);
                    }
                }

                last = next->number;
            }

            arrived_before = game.arrived;
            game.sending_upto = std::max(game.sending_upto, last);

            // A call goes once the writes made before it are there or in this trip
            while (!game.asked.empty() && calls.size() < batch && (next == game.waiting.end() || game.asked.front().after < next->number) &&
                   (bytes == 0 || bytes + game.asked.front().text <= most))
            {
                Call &call = game.asked.front();

                bytes += call.text;
                calls.push_back({{"room", call.room}, {"module", call.module}, {"name", call.name}, {"arguments", std::move(call.arguments)}});
                count_waiting(game, -call.bytes);
                aboard.calls.push_back(std::move(call));
                game.asked.pop_front();
            }

            if (!game.next_coming.empty() || !game.releasing.empty())
            {
                // Players and leases that something left behind is about
                std::set<std::string> left;

                for (; next != game.waiting.end(); ++next)
                {
                    if (is_change(*next))
                    {
                        left.insert(next->arguments.value("token", ""));
                        left.insert(next->arguments.value("player", ""));
                    }
                    else if (std::string player = player_of(*next); !player.empty())
                    {
                        left.insert(player);
                    }
                }

                for (const Call &call : game.asked)
                {
                    if (call.module == "data" && !call.arguments.empty() && call.arguments[0].is_string())
                    {
                        left.insert(call.arguments[0].get<std::string>());
                    }
                }

                // A lease goes back after its last change: the home takes none of it anymore then
                json tokens = json::array();

                std::erase_if(game.releasing, [&](const Released &lease)
                {
                    // Not taken again with the trip that gives it back either: the home grants before it releases, the same lease would come here and end there
                    left.insert(lease.player);

                    if (left.contains(lease.token) || tokens.size() >= batch)
                    {
                        return false;
                    }

                    tokens.push_back(lease.token);
                    released.push_back(lease);
                    return true;
                });

                if (!tokens.empty())
                {
                    extra["renew"]["release"] = tokens;
                    extra["renew"]["keep"] = extra["renew"].value("keep", json::array());
                }

                // Data is taken after everything this server did to it before, the home must see none of that once it lent the data
                std::erase_if(game.next_coming, [&](const std::string &player)
                {
                    if (left.contains(player) || leases.size() >= batch)
                    {
                        return false;
                    }

                    Coming &coming = game.coming.at(player);

                    coming.asked = true;
                    leases.push_back({{"room", coming.room}, {"player", player}});
                    aboard.players.push_back(player);
                    return true;
                });
            }

            if (refresh)
            {
                auto now = Clock::now();

                std::erase_if(game.copies, [&game, now](const auto &entry)
                {
                    bool old = now - entry.second.read_at > kForgetAfter;

                    count_copies(game, old ? -entry.second.bytes : 0);

                    return old;
                });

                for (auto &[key, copy] : game.copies)
                {
                    if (read_keys.size() >= batch)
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
        // The number between is for the second way of this trip, see call(). And the home may do a part of the writes, see below
        extra["trip"] = {{"from", game.name}, {"number", game.trips += 2}, {"parts", true}};
        extra["changes"] = std::move(changes);
        extra["writes"] = std::move(writes);
        extra["reads"] = std::move(reads);
        extra["calls"] = std::move(calls);
        extra["leases"] = std::move(leases);

        auto sent_at = Clock::now();
        auto answer = ansekai::rooms::network::call(game.home, "/api/network/rooms/batch", extra);
        int64_t took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - sent_at).count();

        bool answered = answer || answer.error().status != 0;

        tell_home(game, answered, !answered && answer.error().may_have_run);
        game.slow = !answered || took >= std::chrono::milliseconds(kSlowTrip).count();
        trips++;
        failed_trips += answer ? 0 : 1;

        for (int64_t slowest = slowest_trip.load(); took > slowest && !slowest_trip.compare_exchange_weak(slowest, took);)
        {
        }

        if (!answer)
        {
            json error = answer.error().body.is_object() && answer.error().body.contains("error") ? answer.error().body["error"] : json(kNoAnswer);
            std::vector<std::pair<Call, json>> waiting;

            aboard.fail(error);

            {
                std::scoped_lock lock(game.mutex);

                game.unanswered = answered ? 0 : std::min(game.unanswered + 1, kUnansweredTrips);

                if (game.unanswered == kUnansweredTrips)
                {
                    game.rested_at = Clock::now();
                }

                // The calls behind these would go to the same home and wait for the same writes
                waiting = take_calls(game, json{{"error", error}});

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

                    // A main that went back to 1.18 takes far less over HTTP than one of now: the same trip would be refused until its writes are given up
                    if (answer.error().status == 431 || answer.error().status == 413)
                    {
                        game.most = std::max(game.most / 2, kLeastTrip);
                        game.batch = std::max(game.batch / 2, kLeastBatch);
                    }

                    if (!game.refused_since)
                    {
                        game.refused_since = Clock::now();
                        std::cerr << "the server " << game.home << " refuses the writes of rooms of the game " << game.id << " with " << answer.error().status << ", they wait"
                                  << std::endl;
                    }

                    if (Clock::now() - *game.refused_since > kRefusedFor)
                    {
                        auto dropped = forget_writes(game, last);

                        if (dropped > 0)
                        {
                            std::cerr << "the server " << game.home << " refuses the writes of rooms of the game " << game.id << " with " << answer.error().status << ", " << dropped
                                      << " of them are given up" << std::endl;
                            given_up += static_cast<int64_t>(dropped);
                        }
                    }
                }
            }

            tell(std::move(waiting));

            return {{"error", error}};
        }

        const json answers = answer->value("answers", json::array());
        const json granted = answer->value("leases", json::array());
        std::vector<std::pair<Call, json>> done;

        // Something is in the way of a write at the home, like a row somebody holds: that one and the ones behind it come again, the rest of the trip is done
        const bool part = answer->contains("written");

        last = part ? std::min(last, static_cast<uint64_t>(std::max<int64_t>(whole(*answer, "written", 0), 0))) : last;

        {
            std::scoped_lock lock(game.mutex);

            game.refused_since.reset();
            game.unanswered = 0;

            // The home needed the data of these players itself, the copy here is an old one from now on
            for (const json &token : answer->value("gone", json::array()))
            {
                auto held = std::ranges::find_if(game.held, [&token](const auto &entry) { return token == entry.second.token; });

                if (held != game.held.end())
                {
                    drop_held(game, held);
                }
            }

            // Before the data that came: what the home has already isn't put on top of it
            forget_writes(game, last);

            // A call that has to see one of the writes that come again stands in front of its line again, until its time is over
            for (std::size_t index = aboard.calls.size(); index-- > 0;)
            {
                Call &call = aboard.calls[index];

                if (!part || !answers.is_array() || index >= answers.size() || !answers[index].is_null() || Clock::now() >= call.until)
                {
                    continue;
                }

                call.arguments = std::move(extra["calls"][index]["arguments"]);
                count_waiting(game, call.bytes);
                game.asked.push_front(std::move(call));
                aboard.calls[index].done = nullptr;
            }

            if (part)
            {
                // The home gives leases back only after the last writes of their rooms
                game.releasing.insert(game.releasing.end(), released.begin(), released.end());
                game.pause_until = Clock::now() + kPartPause;
            }

            const json read = answer->value("reads", json::array());

            // The home read these after the writes of this trip, a copy written to since then waits for the next trip
            for (std::size_t index = 0; index < read_keys.size() && read.is_array() && index < read.size(); index++)
            {
                auto copy = game.copies.find(read_keys[index]);

                int64_t revision = whole(*answer, read_keys[index].starts_with("realtime.") ? "revision" : "stamp", 0);

                // A change the home sent since may be newer than this read
                if (copy != game.copies.end() && copy->second.written <= std::max(last, arrived_before) && read[index].is_object() && !read[index].contains("error") &&
                    revision >= copy->second.revision)
                {
                    set_answer(game, copy->second, read[index]);
                    copy->second.revision = revision;
                }
            }

            for (std::size_t index = 0; index < aboard.players.size(); index++)
            {
                auto calls_of = arrive(game, aboard.players[index], granted.is_array() && index < granted.size() ? granted[index] : json(nullptr));

                done.insert(done.end(), std::make_move_iterator(calls_of.begin()), std::make_move_iterator(calls_of.end()));
            }

            aboard.players.clear();
            trim_copies(game);
        }

        std::vector<Call> asked = std::exchange(aboard.calls, {});

        for (std::size_t index = 0; index < asked.size(); index++)
        {
            if (asked[index].done)
            {
                done.emplace_back(std::move(asked[index]), answers.is_array() && index < answers.size() && !answers[index].is_null() ? answers[index] : error_of("the home of the game didn't answer the call"));
            }
        }

        tell(std::move(done));

        return *answer;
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

    // Memory of a write beside its arguments: the write itself and its places in the maps of the last ones
    constexpr int64_t kWriteBytes = 256;

    void add_write(Game &game, Write write)
    {
        write.text = ansekai::core::text_size(write.arguments);
        write.bytes = kWriteBytes + memory_of(write.arguments);
        count_waiting(game, write.bytes);
        game.waiting.push_back(std::move(write));
    }

    void replace_arguments(Game &game, Write &write, json arguments)
    {
        int64_t bytes = kWriteBytes + memory_of(arguments);

        count_waiting(game, bytes - write.bytes);
        write.text = ansekai::core::text_size(arguments);
        write.bytes = bytes;
        write.arguments = std::move(arguments);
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
                replace_arguments(game, *waiting, std::move(change));
                return;
            }
        }

        uint64_t number = game.next_number++;

        add_write(game, {number, room, "data", "change", std::move(change)});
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

        // A bigger value needs its place too, without one the set is refused like a new one
        if (!has_place(game, write.bytes - earlier->bytes))
        {
            return std::nullopt;
        }

        earlier->room = write.room;
        replace_arguments(game, *earlier, write.arguments);

        return earlier->number;
    }

    // Data of a player goes back to the home, the caller holds the mutex
    std::map<std::string, Held>::iterator drop_held(Game &game, std::map<std::string, Held>::iterator held)
    {
        count_held(game, held->second, -held->second.bytes);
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

        if (game.waiting.size() >= kMaxWaiting || !has_place(game, kWriteBytes + memory_of(arguments)))
        {
            return error_of(kFarBehind);
        }

        if (name == "delete")
        {
            std::optional<int64_t> version = arguments.size() > 2 && arguments[2].is_number() ? std::optional(arguments[2].get<int64_t>()) : std::nullopt;
            bool removed = entry != held.entries.end() && (!version || *version == entry->second.second);

            if (removed)
            {
                game.space = game.space >= 0 ? game.space + size_of(key, entry->second.first) : game.space;
                count_held(game, held, -memory_of(key, entry->second.first));
                held.entries.erase(entry);
                add_change(game, room, player, held, key, std::nullopt);
            }

            return {{"n", 1}, {"values", {{"1", removed}}}};
        }

        json value;

        if (name == "set")
        {
            value = arguments.size() > 2 ? arguments[2] : json(nullptr);

            if (!ansekai::data::storable(value) || ansekai::core::text_size(value) > ansekai::data::kMaxValueSize)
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
        int64_t memory = memory_of(key, value) - (entry == held.entries.end() ? 0 : memory_of(key, entry->second.first));

        // What the players had when they came is there, what the rooms add to it has an end too
        if (memory > 0 && game.held_bytes + memory > 2 * kMaxHeldOfGame)
        {
            return error_of(kTooMuchHeld);
        }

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

        count_held(game, held, memory);
        held.entries[key] = {value, version};
        add_change(game, room, player, held, key, value);

        return name == "increment" ? json{{"n", 1}, {"values", {{"1", value}}}} : json{{"n", 0}, {"values", json::object()}};
    }

    // The data of a player came from the home: every call on it is done here from now on. False when it stays there
    bool take_in(Game &game, const std::string &player, const json &lease)
    {
        if (!lease.is_object() || !lease.contains("token") || !lease["token"].is_string())
        {
            return false;
        }

        Held held;

        held.token = lease["token"].get<std::string>();
        held.used_at = Clock::now();
        held.next_change = static_cast<uint64_t>(std::max<int64_t>(whole(lease, "seq", 0), 0)) + 1; // On from what the home wrote of this lease before
        game.space = whole(lease, "space", game.space);

        // The home took it back while the answer was on its way: this lease is closed there
        if (game.revoked.erase(held.token) > 0)
        {
            return false;
        }

        for (const json &entry : lease.value("entries", json::array()))
        {
            if (!entry.is_object() || !entry.contains("key") || !entry["key"].is_string())
            {
                continue;
            }

            held.entries[entry["key"].get<std::string>()] = {entry.contains("value") ? entry["value"] : json(nullptr), whole(entry, "version", 1)};
        }

        // Writes of this server that the home doesn't have yet aren't in what it lent: they go on top, in their order,
        // each counts a version as the home will when it writes it
        for (const Write &write : game.waiting)
        {
            const json &arguments = write.arguments;
            bool change = is_change(write) && arguments.value("player", "") == player;
            bool plain = player_of(write) == player && (write.name == "set" || write.name == "delete") && arguments.size() >= 2 && arguments[1].is_string();

            if (!change && !plain)
            {
                continue;
            }

            std::string key = change ? arguments.value("key", "") : arguments[1].get<std::string>();
            bool removed = change ? arguments.value("op", "") == "delete" : write.name == "delete";
            auto entry = held.entries.find(key);

            if (removed)
            {
                if (entry != held.entries.end())
                {
                    held.entries.erase(entry);
                }

                continue;
            }

            json value = change ? arguments.value("value", json(nullptr)) : (arguments.size() > 2 ? arguments[2] : json(nullptr));

            held.entries[key] = {std::move(value), entry != held.entries.end() ? entry->second.second + 1 : 1};
        }

        if (auto known = game.held.find(player); known != game.held.end())
        {
            drop_held(game, known);
        }

        // From here on the player is read from the held data, nobody keeps a copy fresh: it would answer again, with old values, when the data goes back
        std::erase_if(game.copies, [&game, &player](const auto &entry)
        {
            bool his = is_copy_of(entry.first, player);

            count_copies(game, his ? -entry.second.bytes : 0);

            return his;
        });

        int64_t bytes = 0;

        for (const auto &[key, entry] : held.entries)
        {
            bytes += memory_of(key, entry.first);
        }

        auto &here = game.held[player] = std::move(held);

        count_held(game, here, bytes);

        return true;
    }

    std::optional<json> over_network(Game &game, Call call);

    // The home answered for the data of a player: the calls that waited for it run on it, or go to the home one by one when it stays there
    // Gives the calls that have their answer now, the caller holds the mutex
    std::vector<std::pair<Call, json>> arrive(Game &game, const std::string &player, const json &lease)
    {
        std::vector<std::pair<Call, json>> done;
        auto coming = game.coming.find(player);
        std::vector<Call> calls = std::move(coming->second.calls);

        // Off the list first: nothing that goes wrong below may leave later calls waiting for data that never comes
        game.coming.erase(coming);

        if (!take_in(game, player, lease))
        {
            game.cooldown[player] = Clock::now() + kCooldown;
        }

        for (Call &call : calls)
        {
            count_waiting(game, -call.bytes);

            auto held = game.held.find(player);

            if (held != game.held.end())
            {
                json answer = run_held(game, call.room, player, held->second, call.name, call.arguments);

                done.emplace_back(std::move(call), std::move(answer));
                continue;
            }

            Call hears;

            hears.done = call.done;

            if (auto answer = over_network(game, std::move(call)))
            {
                done.emplace_back(std::move(hears), std::move(*answer));
            }
        }

        return done;
    }
} // namespace

/**
 * Run a call of a room on the home of its game
 */
namespace
{
    // A call in line for the next trip, its answer comes with that trip
    std::optional<json> ask(Game &game, Call call)
    {
        call.text = ansekai::core::text_size(call.arguments);
        call.bytes = static_cast<int64_t>(sizeof(Call)) + memory_of(call.arguments);
        call.after = game.next_number - 1;

        if (game.asked.size() >= kMaxCalls || !has_place(game, call.bytes))
        {
            return error_of(kTooManyCalls);
        }

        count_waiting(game, call.bytes);
        game.asked.push_back(std::move(call));

        return std::nullopt;
    }

    // A write that answered already waits for the next trip, the copies show it at once
    json write_later(Game &game, const Call &call, json now)
    {
        Write write{0, call.room, call.module, call.name, call.arguments};

        write.bytes = kWriteBytes + memory_of(write.arguments);

        // A merged set keeps the place of the one it joined, the copies count from that number
        if (auto merged = merge_set(game, write))
        {
            write.number = *merged;
            apply(game, write);
            trim_copies(game);

            return now;
        }

        if (game.waiting.size() >= kMaxWaiting || !has_place(game, write.bytes))
        {
            return error_of(kFarBehind);
        }

        write.number = game.next_number++;
        apply(game, write);

        if (write.module == "realtime" && write.name == "set" && write.arguments[0].is_string())
        {
            game.last_set[write.arguments[0].get<std::string>()] = write.number;
        }

        add_write(game, std::move(write));
        trim_copies(game);

        return now;
    }

    // A call on what isn't held here. Empty when it waits for a trip, its answer goes to who made it then; the caller holds the mutex
    std::optional<json> over_network(Game &game, Call call)
    {
        if (is_read(call.module, call.name))
        {
            std::string key = copy_key(call.module, call.name, call.arguments);

            if (auto copy = game.copies.find(key); copy != game.copies.end())
            {
                copy->second.read_at = Clock::now();

                return copy->second.answer;
            }

            // The first read of a key waits for the home once, the copy answers every read after it
            std::string player = call.module == "data" && !call.arguments.empty() && call.arguments[0].is_string() ? call.arguments[0].get<std::string>() : "";

            call.done = [&game, key, player, done = std::move(call.done)](json answer)
            {
                std::unique_lock lock(game.mutex);

                // The data of the player came with the same trip: the answer is right, but a copy of it is no use anymore
                if (answer.is_object() && !answer.contains("error") && (player.empty() || !game.held.contains(player)))
                {
                    auto [copy, added] = game.copies.try_emplace(key);

                    // A write of this server that came meanwhile is newer than the answer
                    if (added || copy->second.written <= game.arrived)
                    {
                        set_answer(game, copy->second, std::move(answer));
                    }

                    copy->second.read_at = Clock::now();
                    answer = copy->second.answer;
                    trim_copies(game);
                }

                lock.unlock();
                done(std::move(answer));
            };

            return ask(game, std::move(call));
        }

        if (auto now = answer_now(call.module, call.name, call.arguments))
        {
            return write_later(game, call, std::move(*now));
        }

        // Anything else needs the answer of the home, the writes before it go along so it sees them
        return ask(game, std::move(call));
    }

    // Run a call of a room: held data, a copy and a write answer at once. Empty when it waits for a trip; the caller holds the mutex
    std::optional<json> run_call(Game &game, Call call)
    {
        // The data of a player in a room here is held here: the first call takes it from the home, every call after it answers at once
        if (call.module == "data" && !call.arguments.empty() && call.arguments[0].is_string())
        {
            std::string player = call.arguments[0].get<std::string>();

            if (auto held = game.held.find(player); held != game.held.end())
            {
                return run_held(game, call.room, player, held->second, call.name, call.arguments);
            }

            auto coming = game.coming.find(player);
            auto cool = game.cooldown.find(player);
            bool stays = cool != game.cooldown.end() && cool->second > Clock::now(); // The home keeps it for now

            // Past what this server holds, the player is reached over the network
            if (coming == game.coming.end() && !stays && !may_hold(game))
            {
                game.cooldown[player] = Clock::now() + kCooldown;
                stays = true;
            }

            if (coming != game.coming.end() || !stays)
            {
                call.bytes = static_cast<int64_t>(sizeof(Call)) + memory_of(call.arguments);

                if (game.coming.size() >= kMaxCalls || !has_place(game, call.bytes))
                {
                    return error_of(kTooManyCalls);
                }

                if (coming == game.coming.end())
                {
                    coming = game.coming.emplace(player, Coming{.room = call.room, .until = call.until, .calls = {}}).first;
                    game.next_coming.push_back(player);
                }

                count_waiting(game, call.bytes);
                coming->second.calls.push_back(std::move(call));

                return std::nullopt;
            }
        }

        return over_network(game, std::move(call));
    }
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
    auto start = Clock::now();
    auto promise = std::make_shared<std::promise<json>>();
    std::shared_future<json> answer = promise->get_future().share();
    bool at_once = answer_now(module, name, arguments).has_value();
    Call call;

    call.room = room_id;
    call.module = module;
    call.name = name;
    call.arguments = std::move(arguments);
    call.done = [promise, mail = module == "mail"](json value)
    {
        // A home of an older version knows no mails, for the code that is a game that has none and no error
        if (mail && value.is_object() && value.contains("error") && (value["error"] == "room_not_found" || value["error"] == "there is no such call"))
        {
            value = {{"n", 2}, {"values", {{"1", false}, {"2", "mail_off"}}}, {"logs", {ansekai::game_mail::log_line({.done = false, .word = "mail_off", .detail = ""})}}};
        }

        // Nor does 1.21.0 know their languages. The mail stays where it is until that server has its update, and the code hears no error
        if (mail && value.is_object() && value.contains("error") && value["error"].is_string() &&
            value["error"].get_ref<const std::string &>().contains("mail.send takes from, template, params and key"))
        {
            value = {{"n", 2}, {"values", {{"1", false}, {"2", "no_language"}}}, {"logs", {"warning: mail not sent: the server of this game is being updated and knows no languages of mails yet (no_language)"}}};
        }

        promise->set_value(std::move(value));
    };
    call.until = start + kCallWait;

    {
        std::scoped_lock lock(game->mutex);

        if (auto now = run_call(*game, std::move(call)))
        {
            return {std::move(*now), 0, {}};
        }
    }

    // The code goes on when the answer is there, the next regular trip of the game takes the call with many others
    if (later && !at_once)
    {
        return {nullptr, 0, answer};
    }

    // The code can't wait on its own, so this thread does. The trips are those of the game: one that this thread made itself could hang for longer than
    // the call has left, and cut short it would fail for every other call on it
    hurry();

    bool there = answer.wait_until(start + kCallWait) == std::future_status::ready;
    int64_t waited = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();

    return {there ? answer.get() : error_of(kNoAnswer), waited};
}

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
    int64_t kept = kept_bytes.load();

    {
        std::scoped_lock lock(games_mutex);

        for (const auto &[id, game] : games)
        {
            std::scoped_lock game_lock(game->mutex);

            count++;
            writes += game->waiting.size();
            calls += game->asked.size() + game->coming.size();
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

    return std::format("rooms of games on other servers: {} games, {} writes and {} calls waiting, {} players held in {} KB, {} copies, {} KB with what waits, {} trips home in a minute, "
                       "{} failed, the slowest {} ms",
                       count, writes, calls, players, (held_bytes.load() + 999) / 1000, copies, (kept + 999) / 1000, made, failed, slowest);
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

            update(copy_key(data ? "data" : "cache", "get", get), [&](Copy &copy) { set_answer(*game, copy, one_value(value)); });

            if (data)
            {
                update(copy_key("data", "list", json::array({player})), [&](Copy &copy)
                {
                    if (!copy.answer.contains("values") || !copy.answer["values"].contains("1") || !copy.answer["values"]["1"].is_object())
                    {
                        return;
                    }

                    put_in_list(*game, copy, key, value.is_null() ? nullptr : &value);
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
                set_answer(*game, copy, one_value(deleted ? json(nullptr) : value));
                copy.revision = revision;
            }
            else if (key.starts_with("realtime.list ") && under(path, other) && copy.answer.contains("values") && copy.answer["values"].contains("1") &&
                     copy.answer["values"]["1"].is_object())
            {
                put_in_list(*game, copy, path, deleted ? nullptr : &value);
                copy.revision = revision;
            }
        }
    }

    trim_copies(*game);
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
            std::erase_if(game->revoked, [](const auto &entry) { return entry.second < Clock::now(); });

            // Far more than there are players on their way, the home makes them up
            if (game->revoked.size() < kMaxRevoked)
            {
                game->revoked[token] = Clock::now() + std::chrono::minutes(1);
            }

            return json::object();
        }

        if (release && here)
        {
            drop_held(*game, held);
            std::erase_if(game->taken, [](const auto &entry) { return Clock::now() - entry.second.second > std::chrono::minutes(1); });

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

            // A home that refuses trips may do it for what they read, the writes go without
            refresh = !game.copies.empty() && !game.refused_since && Clock::now() - game.refreshed_at >= kFresh;
            writes = !game.waiting.empty() || !game.asked.empty() || !game.next_coming.empty() || !game.releasing.empty();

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
                        game.releasing.push_back({held->second.token, held->first});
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

        json answer = trip(game, extra, refresh, Clock::now() + kFlushFor);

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
    auto reported = Clock::now();
    ansekai::core::ThreadPool pool(kTripThreads, ansekai::core::PoolLimits{.queue = 65536, .running = kTripsToHome});
    ansekai::core::ThreadPool slow(kSlowTripThreads, ansekai::core::PoolLimits{.queue = 65536, .running = kTripsToHome});

    while (!stop.stop_requested())
    {
        {
            std::unique_lock lock(round_mutex);

            next_round.wait_for(lock, stop, kRound, [] { return wanted; });
            wanted = false;
        }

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
                       entry.second->coming.empty() && entry.second->releasing.empty();
            });

            for (const auto &[id, game] : games)
            {
                known.push_back(game);
            }
        }

        // The games of a home stand in line together, a trip that takes long is still the turn of its game
        for (const auto &game : known)
        {
            give_up_late(*game);

            if (game->working.exchange(true))
            {
                continue;
            }

            bool queued = (game->slow ? slow : pool).submit(ansekai::core::Lane{game->home + "\n" + game->id, game->home}, [game]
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
            game.releasing.push_back({held->second.token, held->first});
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
                    json answer = trip(*game, json::object(), false, until);

                    failed = answer.contains("error") || answer.contains("written") || failed;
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
