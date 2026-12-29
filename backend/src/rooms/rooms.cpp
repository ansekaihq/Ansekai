#include "ansekai/rooms/rooms.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/core/allowance.hpp"
#include "ansekai/core/crashes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/jams/jams.hpp"
#include "ansekai/link/sessions.hpp"
#include "ansekai/logs/logs.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/updating.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/plugins/code_cache.hpp"
#include "ansekai/plugins/history.hpp"
#include "ansekai/plugins/replica.hpp"
#include "ansekai/plugins/vm.hpp"
#include "ansekai/realtime/hub.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/rooms/remote_data.hpp"
#include "ansekai/rooms/sync.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/cpu.hpp"
#include "ansekai/usage/spend.hpp"
#include "ansekai/usage/usage.hpp"
#include "ansekai/webtransport/server.hpp"
#include "ansekai/wire/wire.hpp"
#include "ansekai/worlds/room_world.hpp"
#include "ansekai/worlds/shapes.hpp"
#include "ansekai/metrics/metrics.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <format>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <stop_token>
#include <thread>
#include <unordered_map>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::plugins::LoopMachine;
using ansekai::plugins::Outcome;
using ansekai::plugins::Tick;
using ansekai::plugins::TickResult;
using ansekai::realtime::Channel;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr unsigned kThreads = 8; // Their own threads, like loops, a busy room can't slow down the API
constexpr unsigned kThreadsOfGame = 4; // The rooms of one game run on half of them at most
constexpr unsigned kStarters = 24;               // Starts of rooms on other servers that code opened, at once,
constexpr unsigned kStartersOfNode = 6;          // of them on one server,
constexpr unsigned kStartersOfGame = 3;          // and of these for one game: half are left when one opens many
constexpr unsigned kWorldStarters = 12;          // Rooms with a world may take a minute, they have threads of their own,
constexpr unsigned kWorldStartersOfNode = 3;     // these for one server, one for each game
constexpr std::chrono::seconds kStartWait(2);    // A run that opened rooms elsewhere waits this long for all of them, and who joins one that starts
constexpr std::chrono::seconds kLineWait(6);     // Who joins one that stands in line behind others of its game waits this long for its turn
constexpr std::chrono::milliseconds kShortWait(200); // Everybody who joins waits this long, a room of this server needs a moment. For the longer waits there are
constexpr int kSeats = 4;                        // this many places, half of the threads of the requests,
constexpr int kSeatsOfGame = 2;                  // and of them for one game
constexpr std::chrono::seconds kAskWait(3);      // A server that is told of a player or of the end of a room answers in this time
constexpr std::chrono::seconds kLeaveAlone(10);  // One that didn't isn't asked by the same game for this long
constexpr unsigned kClosers = 4;                 // Rooms on other servers that are told to end at once,
constexpr unsigned kClosersOfNode = 2;           // and on one of them
constexpr std::chrono::seconds kSlowFor(10);     // The runs of a game after one that waited in vain don't wait for that server
constexpr std::chrono::seconds kPlaceHeld(90); // A new room keeps its place while its row waits for the commit of who opened it, a room elsewhere may take a minute to start
constexpr std::size_t kQueue = 4096; // One game takes a quarter of it and one home half, the rooms of the others still find room
constexpr std::size_t kMaxRemoteRooms = 10000;       // Rooms this server runs for other homes
constexpr std::size_t kMaxRemoteRoomsOfHome = 5000;  // Of one home among them
constexpr std::size_t kMaxEvents = 1024;        // Waiting in one room, a flood of messages is dropped above this
constexpr std::size_t kLeastMessages = 16;      // Of one player, however many are in the room
constexpr std::size_t kNotesOfPlayer = 512;     // Moves, inputs, acks and pongs of one player that wait for the next step, a second of a fast client,
constexpr std::size_t kInboxOfPlayer = 512 * 1024; // the bytes of its inputs among them
constexpr std::size_t kMaxNotes = 65536;           // and those of all players of a room
constexpr std::size_t kMaxMessageBytes = 8 * 1024 * 1024; // Messages of a room that wait for its code
constexpr std::chrono::seconds kKickedFor(3);      // A kicked player comes back after its old sockets closed
constexpr std::size_t kEventsInStep = 256;      // Run before one tick, the rest wait for the next one
constexpr std::chrono::milliseconds kEventsTime(20); // The events of one step stop after this, a flood of slow messages can't hold a thread for seconds
constexpr int kMaxStrikes = 5;                  // Failures in a row, then the room ends
constexpr std::chrono::microseconds kMaxTickBudget(50000);
constexpr std::chrono::microseconds kEventBudget(20000);
constexpr std::chrono::microseconds kStartBudget(100000);
constexpr std::chrono::milliseconds kQuietCheck(250); // A room that ticks once a second still hears its players this often
constexpr std::chrono::seconds kTicketLife(60);
constexpr std::size_t kMaxWaitingLogs = 10000;     // Of every game between two writes a few seconds apart,
constexpr std::size_t kMaxWaitingLogsOfGame = 1000; // and of one, also what waits for the home of a room
constexpr int kLogsInSecond = 20;
constexpr int kOwnThreadRate = 128; // A room this fast gets a thread of its own, the pool can't keep its ticks on time
constexpr std::chrono::microseconds kSpin(300); // The end of a wait for a tick of its own is spent awake, a sleep wakes too late
constexpr std::chrono::seconds kPingEvery(1);
constexpr std::chrono::seconds kSyncFullEvery(1); // Every synced object to every player, a snapshot lost in a datagram is fixed by the next one
constexpr std::size_t kPingsKept = 4;   // A pong may answer one of the last few pings
constexpr std::chrono::seconds kSilentFor(10); // A player that answered pings and stopped for this long lost its line, its seat goes
constexpr double kMaxPing = 5.0;        // Seconds, an answer later than this tells nothing
constexpr double kPingSmoothing = 0.2;  // How much a new answer moves the ping

constexpr int kRemoteBudget = 2000;       // Milliseconds of threads a second for the rooms of a game whose home doesn't tell what its plan has,
constexpr int kMostBudget = 4000;         // and the most a home can ask for, all threads of a game
constexpr std::chrono::minutes kTellSlowEvery(1);
constexpr std::chrono::seconds kQuietTurn(1); // A room that had no turn this long gets one next to the busy ones of its game

namespace
{
    std::atomic<ansekai::link::SessionTable *> sessions{nullptr}; // TCP and UDP clients of rooms live there

    std::string socket_key(const std::string &room, const std::string &player)
    {
        return std::string(ansekai::rooms::kSocketPrefix) + room + ":" + player;
    }

    // A WebSocket closes by itself on the next look, a session of TCP or UDP has to be dropped
    // Not at once: the last push still waits for the link server and needs the session, the room refuses the messages until then
    std::mutex drops_mutex;
    std::vector<std::pair<std::chrono::steady_clock::time_point, std::string>> drops;

    void drop_sessions(const std::string &room, const std::vector<std::string> &players)
    {
        std::scoped_lock lock(drops_mutex);

        for (const std::string &player : players)
        {
            drops.emplace_back(std::chrono::steady_clock::now() + std::chrono::seconds(1), socket_key(room, player));
        }
    }

    void run_drops()
    {
        auto *table = sessions.load();
        std::vector<std::string> due;

        {
            std::scoped_lock lock(drops_mutex);

            std::erase_if(drops, [&due](const auto &drop)
            {
                bool ready = drop.first <= std::chrono::steady_clock::now();

                if (ready)
                {
                    due.push_back(drop.second);
                }

                return ready;
            });
        }

        for (const std::string &key : due)
        {
            if (table)
            {
                table->remove_game(key);
            }
        }
    }

    // The clock rooms tell their players, seconds since 1970 so every server of the network says the same
    double wall_seconds()
    {
        return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // An event in the binary format, a player that said hello in binary gets these
    std::string event_bytes(std::string_view name, const json &data)
    {
        ansekai::wire::Writer writer;

        writer.byte(ansekai::plugins::replica::kEvent);
        writer.text(name);
        writer.json(data);

        return writer.take();
    }

    struct Event
    {
        std::string phase; // join, leave or message
        std::string player;
        std::string message;
    };

    // An input, an ack or a pong that came on a network thread, the room takes it at its next step
    struct Note
    {
        std::string type;
        std::string player;
        std::string message; // The JSON of an input
        uint64_t seq = 0;    // Of an ack
        double time = 0;     // Of a pong
        double came = 0;     // When a pong came, the wait in the inbox is no part of the ping
        ansekai::rooms::Move move; // Of a synced object
    };

    class Room final : public ansekai::plugins::RoomLink
    {
    public:
        Room() = default;

        // Its machine and its world are freed for the game too, what its code or its level broke may show only then
        ~Room() override
        {
            ansekai::core::crashes::Running running(game_id, access.account);

            machine.reset();
            world.reset();
        }

        Room(const Room &) = delete;
        Room &operator=(const Room &) = delete;

        std::string id;
        std::string game_id;
        std::string template_name;
        std::string region;
        std::shared_ptr<const std::string> bytecode;
        std::string data = "null";
        int rate = 1;
        int max_players = 16;
        int budget_ms = kRemoteBudget; // Time of the shared threads that all rooms of its game have in a second
        Clock::time_point last_turn = Clock::now();
        std::optional<std::chrono::seconds> empty_close;
        ansekai::rooms::Connection connection;
        Clock::time_point closes_at;
        ansekai::players::GameAccess access;

        // A room for a game of another server: its home keeps the record, the use and the logs go there with the beats
        bool remote_room = false;
        std::string home;
        std::atomic<int64_t> beat_ticks{0};
        std::atomic<int64_t> beat_errors{0};
        std::atomic<int64_t> beat_micros{0};
        std::atomic<int64_t> beat_cpu_micros{0};
        std::atomic<int64_t> beat_byte_seconds{0};
        std::atomic<int64_t> beat_late{0}; // Ticks that took longer than their time, for the graphs of the game on its home
        std::atomic<int64_t> beat_sent{0};     // Bytes to and from the players of a room of a game of another server, its beat tells the home
        std::atomic<int64_t> beat_received{0};
        std::mutex told_mutex;
        std::map<std::string, int64_t> told; // Everything the beats said so far, so a home that heard one whose answer got lost counts it once
        std::atomic<int64_t> sent_bytes{0};     // The same of every room here, the graphs of this server take them each minute
        std::atomic<int64_t> received_bytes{0};

        // Bytes of the players, both ways
        void count_bytes(int64_t sent, int64_t received)
        {
            sent_bytes += sent;
            received_bytes += received;

            if (remote_room)
            {
                beat_sent += sent;
                beat_received += received;
            }
        }

        // Send to one player and count it
        void deliver(const std::shared_ptr<Channel> &channel, bool binary, const std::string &data)
        {
            binary ? channel->send_binary(data) : channel->send(data);
            count_bytes(static_cast<int64_t>(data.size()), 0);
        }
        std::vector<ansekai::logs::Line> beat_logs; // Under the mutex
        std::vector<ansekai::logs::Line> beat_cheats; // Reports of cheats for the home of the game, under the mutex
        std::atomic<int64_t> waited_calls{0};       // Calls of the code that waited for the home since the last beat
        std::atomic<int64_t> waited_micros{0};

        // Only the job that holds busy touches these
        std::shared_ptr<const ansekai::worlds::Built> world_shapes; // The world of its template, the rooms of the server share it
        std::unique_ptr<ansekai::worlds::RoomWorld> world;          // Before the machine, so the machine that reaches it goes first
        std::unique_ptr<LoopMachine> machine;
        bool started = false;
        int strikes = 0;
        int late_worlds = 0; // Steps of the world in a row that ran out of time
        int64_t ticks = 0;
        Clock::time_point last_tick = Clock::now();
        Clock::time_point log_window = Clock::now();
        int log_lines = 0;
        std::unique_ptr<ansekai::plugins::history::History> history; // Made with the rate when the room starts
        Clock::time_point pinged_at{};

        std::atomic<bool> busy{false};
        std::atomic<bool> finished{false};
        std::atomic<bool> quiet{false}; // Its code has no tick, the job that makes the machine says so for the scheduler, which never touches the machine
        std::atomic<std::size_t> memory{0};
        std::atomic<int64_t> metered_at{0};

        mutable std::mutex mutex;

        // Inputs, acks and pongs wait here under a lock of their own: the network threads add to it and never wait behind a step of the room
        std::mutex inbox_mutex;
        std::vector<Note> inbox;
        std::set<std::string> greeted; // Players in the room who said hello, only their notes take the quick way
        std::set<std::string> out;     // The kicked ones, for the network threads that ask which sockets close

        // What waits in the inbox of each player, one that floods fills its own part
        struct Waits
        {
            std::size_t notes = 0;
            std::size_t bytes = 0;
        };

        std::map<std::string, Waits> inbox_of;

        // A player said hello or left, the quick way follows
        void greet(const std::string &player, bool in)
        {
            std::scoped_lock lock(inbox_mutex);

            in ? (void)greeted.insert(player) : (void)greeted.erase(player);
        }

        std::set<std::string> allowed;                                // Empty lets every player of the game in
        std::map<std::string, std::weak_ptr<Channel>> connected;
        std::map<std::string, Clock::time_point> kicked;              // Their sockets close, a moment later they can join again
        std::deque<Event> events;
        std::size_t messages = 0;                          // Of the players among them, joins, leaves and cheats don't count
        std::size_t message_bytes = 0;
        std::map<std::string, std::size_t> messages_of;
        std::size_t cheats_waiting = 0;
        Clock::time_point empty_since = Clock::now();
        bool closing = false;
        std::string close_reason;
        std::string close_result = "null";
        std::map<std::string, double> pings;            // Seconds there and back by player
        std::map<std::string, double> lowest_pings;     // The lowest of them since the player came, a ping made high later changes nothing
        std::map<std::string, Clock::time_point> heard; // The last pong of the players whose client answers pings
        std::deque<double> ping_times;                  // The times the last pings carried

        // How a player talks to the room and what it has of the state, under the mutex
        struct Seat
        {
            bool binary = false;
            uint32_t acked = 0; // The newest change it said it has
            ansekai::plugins::replica::Viewer viewer;
        };

        std::map<std::string, Seat> seats;
        ansekai::plugins::replica::Replica replica; // Only the job that holds busy touches it
        ansekai::rooms::Sync sync;                  // Under the mutex: the answers of calls spawn into it, the job checks its moves
        std::set<std::string> sync_greet;           // Players that said hello and get every object with the next step, under the mutex
        Clock::time_point sync_full_at{};           // Every object goes to everyone now and then, a datagram that got lost doesn't stay lost
        double sync_stepped_at = 0;                 // The world of the room moved on to this moment, under the mutex
        std::map<std::string, Clock::time_point> cheat_logged; // Only the job touches it: one line of the log a second for each player
        std::optional<double> kick_suspicion;                  // Of the template, a player with more is kicked

        std::string room_id() const override
        {
            return id;
        }

        std::string room_data() const override
        {
            return data;
        }

        std::vector<std::string> room_players() const override
        {
            std::scoped_lock lock(mutex);
            std::vector<std::string> players;

            for (const auto &[player, channel] : connected)
            {
                players.push_back(player);
            }

            return players;
        }

        bool room_send(const std::string &player, const std::string &text) override
        {
            std::shared_ptr<Channel> channel;
            bool binary = false;

            {
                std::scoped_lock lock(mutex);
                auto found = connected.find(player);

                if (found == connected.end())
                {
                    return false;
                }

                channel = found->second.lock();
                binary = seats[player].binary;
            }

            if (channel)
            {
                deliver(channel, binary, binary ? event_bytes("room.message", json::parse(text)) : R"({"event":"room.message","data":)" + text + "}");
            }

            return channel != nullptr;
        }

        void room_broadcast(const std::string &text) override
        {
            std::string json_text;
            std::string bytes;

            for (const auto &[channel, binary] : targets())
            {
                if (binary)
                {
                    bytes = bytes.empty() ? event_bytes("room.message", json::parse(text)) : bytes;
                    deliver(channel, true, bytes);
                }
                else
                {
                    json_text = json_text.empty() ? R"({"event":"room.message","data":)" + text + "}" : json_text;
                    deliver(channel, false, json_text);
                }
            }
        }

        bool room_kick(const std::string &player) override
        {
            std::shared_ptr<Channel> channel;
            bool binary = false;

            {
                std::scoped_lock lock(mutex);
                auto found = connected.find(player);

                if (found == connected.end())
                {
                    return false;
                }

                channel = found->second.lock();
                binary = seats[player].binary;
                kicked[player] = Clock::now();
                gone(player);

                std::scoped_lock quick(inbox_mutex);

                out.insert(player);
            }

            if (channel)
            {
                deliver(channel, binary, binary ? event_bytes("room.kicked", nullptr) : R"({"event":"room.kicked"})");
            }

            drop_sessions(id, {player});

            return true;
        }

        // A player is out: what the room keeps of one that is in goes, its objects too, and the code hears it. The caller holds the mutex
        void gone(const std::string &player)
        {
            connected.erase(player);
            seats.erase(player);
            heard.erase(player);
            pings.erase(player);
            lowest_pings.erase(player);
            sync_greet.erase(player);
            sync.forget(player, wall_seconds());
            greet(player, false);
            tell("leave", player);
        }

        // The code hears of a player that joined or left. One that comes and goes faster than the room steps is told once: a leave takes back a
        // join nobody heard, so a player has two of these waiting at most
        void tell(const std::string &phase, const std::string &player)
        {
            std::string other = phase == "join" ? "leave" : "join";
            auto last = std::find_if(events.rbegin(), events.rend(), [&](const Event &event) { return event.player == player && (event.phase == "join" || event.phase == "leave"); });

            if (last != events.rend() && last->phase == phase)
            {
                return;
            }

            // Something of the player between them, like a message, keeps both
            bool between = last != events.rend() && std::any_of(events.rbegin(), last, [&](const Event &event) { return event.player == player; });

            if (last != events.rend() && last->phase == other && phase == "leave" && !between)
            {
                events.erase(std::next(last).base());
                return;
            }

            events.push_back({phase, player, ""});
        }

        // Is there room for one more message of a player: one that floods waits behind its own, the others still find room. The caller holds the mutex
        bool takes_message(const std::string &player, std::size_t size)
        {
            return messages < kMaxEvents && message_bytes + size <= kMaxMessageBytes && messages_of[player] < std::max(kMaxEvents / (connected.size() + 1), kLeastMessages);
        }

        void add_message(const std::string &player, std::string text)
        {
            message_bytes += text.size();
            events.push_back({"message", player, std::move(text)});
            messages++;
            messages_of[player]++;
        }

        // The step took this event, the caller holds the mutex
        void took(const Event &event)
        {
            if (event.phase == "message")
            {
                messages--;
                message_bytes -= event.message.size();

                if (auto found = messages_of.find(event.player); found != messages_of.end() && --found->second == 0)
                {
                    messages_of.erase(found);
                }
            }

            cheats_waiting -= event.phase == "cheat" ? 1 : 0;
        }

        void room_close(const std::string &result) override
        {
            std::scoped_lock lock(mutex);

            if (!closing)
            {
                closing = true;
                close_reason = "code";
                close_result = result;
            }
        }

        bool remote() const override
        {
            return remote_room;
        }

        double room_time() const override
        {
            return wall_seconds();
        }

        std::optional<double> room_ping(const std::string &player) const override
        {
            std::scoped_lock lock(mutex);
            auto found = pings.find(player);

            return found != pings.end() ? std::optional(found->second) : std::nullopt;
        }

        ansekai::plugins::history::History *room_history() override
        {
            return history.get();
        }

        ansekai::plugins::replica::Replica *room_state() override
        {
            return &replica;
        }

        ansekai::worlds::RoomWorld *room_world() override
        {
            return world.get();
        }

        std::string room_object_holder(const std::string &key) override
        {
            std::scoped_lock lock(mutex);

            return sync.holder(key);
        }

        void room_object_reclaim(std::size_t index) override
        {
            std::scoped_lock lock(mutex);

            if (world)
            {
                sync.reclaim(index, *world);
            }
        }

        bool room_spectate(const std::string &player, bool on) override
        {
            std::scoped_lock lock(mutex);

            if (!connected.contains(player))
            {
                return false;
            }

            sync.spectate(player, on);

            return true;
        }

        json room_synced(const std::optional<std::string> &owner) override
        {
            std::scoped_lock lock(mutex);

            return sync.listing(owner);
        }

        // The open channels of the players with the format each one asked for
        std::vector<std::pair<std::shared_ptr<Channel>, bool>> targets() const
        {
            std::scoped_lock lock(mutex);
            std::vector<std::pair<std::shared_ptr<Channel>, bool>> live;

            for (const auto &[player, channel] : connected)
            {
                if (auto open = channel.lock())
                {
                    auto seat = seats.find(player);

                    live.emplace_back(std::move(open), seat != seats.end() && seat->second.binary);
                }
            }

            return live;
        }

        // Every player gets what it is missing of the state, the job that holds busy calls this after its steps
        void sync_state()
        {
            replica.flush();

            double time = wall_seconds();
            std::vector<std::tuple<std::shared_ptr<Channel>, bool, std::string>> sends;

            {
                std::scoped_lock lock(mutex);

                for (auto &[player, seat] : seats)
                {
                    auto found = connected.find(player);
                    auto channel = found != connected.end() ? found->second.lock() : nullptr;

                    if (!channel)
                    {
                        continue;
                    }

                    replica.ack(seat.viewer, seat.acked);

                    if (std::string packet = replica.delta(seat.viewer, time, seat.binary); !packet.empty())
                    {
                        sends.emplace_back(std::move(channel), seat.binary, std::move(packet));
                    }
                }
            }

            for (const auto &[channel, binary, packet] : sends)
            {
                deliver(channel, binary, packet);
            }
        }

        // Every player gets the clock of the room with its own ping, it answers at once so the next answer measures the way there and back
        void ping_players()
        {
            double now = wall_seconds();
            std::vector<std::tuple<std::shared_ptr<Channel>, bool, std::string>> sends;

            {
                std::scoped_lock lock(mutex);

                ping_times.push_back(now);

                if (ping_times.size() > kPingsKept)
                {
                    ping_times.pop_front();
                }

                for (const auto &[player, link] : connected)
                {
                    if (auto channel = link.lock())
                    {
                        auto found = pings.find(player);
                        auto seat = seats.find(player);

                        if (seat != seats.end() && seat->second.binary)
                        {
                            ansekai::wire::Writer writer;

                            writer.byte(ansekai::plugins::replica::kPing);
                            writer.f64(now);
                            writer.f64(found != pings.end() ? found->second : std::nan(""));
                            sends.emplace_back(std::move(channel), true, writer.take());
                            continue;
                        }

                        sends.emplace_back(std::move(channel), false,
                                           json{{"event", "room.ping"}, {"time", now}, {"rtt", found != pings.end() ? json(found->second) : json(nullptr)}}.dump());
                    }
                }
            }

            for (const auto &[channel, binary, message] : sends)
            {
                deliver(channel, binary, message);
            }
        }

        // A pong carries the time of a ping that this room sent, anything else is ignored, the caller holds the mutex
        // What came on the network threads since the last step, under the lock of the room; a player that left or was kicked meanwhile is skipped
        void take_inbox()
        {
            std::vector<Note> notes;

            {
                std::scoped_lock lock(inbox_mutex);

                notes.swap(inbox);
                inbox_of.clear();
            }

            for (Note &note : notes)
            {
                if (!connected.contains(note.player) || kicked.contains(note.player))
                {
                    continue;
                }

                if (note.type == "message")
                {
                    // A flood waits for nothing, the room can only run so much
                    if (takes_message(note.player, note.message.size()))
                    {
                        add_message(note.player, std::move(note.message));
                    }
                }
                else if (note.type == "ack")
                {
                    auto &seat = seats[note.player];

                    seat.acked = std::max(seat.acked, static_cast<uint32_t>(std::min<uint64_t>(note.seq, UINT32_MAX)));
                }
                else if (note.type == "pong")
                {
                    take_pong(note.player, note.time, note.came);
                }
                else if (note.type == "move")
                {
                    sync.move(note.player, note.move);
                }
            }
        }

        // The objects of the players after the tick: every move is checked against the world, everyone gets what changed, an owner its corrections
        // The reports go back to the job, which logs them and kicks
        std::vector<ansekai::rooms::Report> sync_step()
        {
            double now = wall_seconds();
            std::vector<std::pair<std::shared_ptr<Channel>, std::string>> sends;
            std::vector<ansekai::rooms::Report> reports;

            {
                std::scoped_lock lock(mutex);

                if (sync.idle(now) && sync_greet.empty())
                {
                    return reports;
                }

                // The world steps with the sync, its time is what went by since the last one
                double seconds = sync_stepped_at > 0 ? std::clamp(now - sync_stepped_at, 0.0, 0.25) : 0;

                sync_stepped_at = now;

                auto output = sync.step(world.get(), now, seconds, pings, lowest_pings);

                late_worlds = world && world->late() ? late_worlds + 1 : 0;

                // A level that is too much for a step ends the room like code that is
                if (late_worlds >= kMaxStrikes && !closing)
                {
                    closing = true;
                    close_reason = "error: the world of the room takes too long to move";
                }

                bool full = Clock::now() - sync_full_at >= kSyncFullEvery;

                sync_full_at = full ? Clock::now() : sync_full_at;

                for (const auto &[player, link] : connected)
                {
                    auto channel = link.lock();

                    if (!channel || !seats[player].binary)
                    {
                        continue;
                    }

                    // With an interest each player hears only of what is near its own objects, an object that comes near or goes away is made
                    // or taken away on its screen
                    auto view = sync.view(player, sync_greet.contains(player), output, now, full);

                    for (const json &object : view.spawned)
                    {
                        sends.emplace_back(channel, event_bytes("sync.spawned", object));
                    }

                    for (uint32_t object : view.despawned)
                    {
                        sends.emplace_back(channel, event_bytes("sync.despawned", {{"object", object}}));
                    }

                    // Who holds an object goes to those that see it and to the one that let it go, not past the interest
                    for (const json &held : output.authority)
                    {
                        if (sync.sees(player, held["object"].get<uint32_t>()))
                        {
                            sends.emplace_back(channel, event_bytes("sync.authority", held));
                        }
                    }

                    for (std::string &packet : view.packets)
                    {
                        sends.emplace_back(channel, std::move(packet));
                    }
                }

                for (const auto &[player, event] : output.owner_events)
                {
                    auto found = connected.find(player);

                    if (auto channel = found != connected.end() ? found->second.lock() : nullptr; channel && seats[player].binary)
                    {
                        sends.emplace_back(std::move(channel), event_bytes("sync.correction", event));
                    }
                }

                sync.sent();
                sync_greet.clear();
                reports = std::move(output.reports);

                // The code of the room hears every report, it decides what a cheat costs
                for (const auto &report : reports)
                {
                    if (cheats_waiting < kMaxEvents)
                    {
                        cheats_waiting++;
                        events.push_back({"cheat", report.player,
                                          json{{"object", report.object}, {"kind", report.kind}, {"by", report.by}, {"suspicion", report.suspicion}}.dump()});
                    }
                }
            }

            for (const auto &[channel, packet] : sends)
            {
                deliver(channel, true, packet);
            }

            return reports;
        }

        // came is when the pong reached the server, a pong that waited in the inbox would count the wait as ping
        void take_pong(const std::string &player, double time, double came)
        {
            double sample = came - time;

            if (std::ranges::find(ping_times, time) == ping_times.end() || sample < 0 || sample > kMaxPing)
            {
                return;
            }

            heard[player] = Clock::now();

            auto [least, first] = lowest_pings.try_emplace(player, sample);

            least->second = first ? sample : std::min(least->second, sample);

            auto [entry, added] = pings.try_emplace(player, sample);

            if (!added)
            {
                entry->second += (sample - entry->second) * kPingSmoothing;
            }
        }

        // Writes and repeated reads answer here at once, a call that needs the home waits for it and is counted for the logs
        HomeAnswer call_home(const std::string &module, const std::string &name, const json &arguments, bool later) override
        {
            auto answer = ansekai::rooms::remote_data::call(home, game_id, id, module, name, arguments, later);

            if (answer.waited_micros > 0)
            {
                waited_calls++;
                waited_micros += answer.waited_micros;
            }

            return {std::move(answer.value), std::move(answer.later)};
        }

        std::vector<std::shared_ptr<Channel>> channels() const
        {
            std::scoped_lock lock(mutex);
            std::vector<std::shared_ptr<Channel>> live;

            for (const auto &[player, channel] : connected)
            {
                if (auto open = channel.lock())
                {
                    live.push_back(std::move(open));
                }
            }

            return live;
        }
    };

    struct Ticket
    {
        std::string room;
        std::string player;
        Clock::time_point expires;
    };

    int64_t clock_milliseconds()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
    }

    // The use of a room that its beats tell the home, by the names it has there
    std::array<std::pair<const char *, std::atomic<int64_t> *>, 8> use_of(Room &room)
    {
        return {{{"ticks", &room.beat_ticks},
                 {"errors", &room.beat_errors},
                 {"micros", &room.beat_micros},
                 {"cpuMicros", &room.beat_cpu_micros},
                 {"byteSeconds", &room.beat_byte_seconds},
                 {"late", &room.beat_late},
                 {"sent", &room.beat_sent},
                 {"received", &room.beat_received}}};
    }

    // What a room used since the last beat, and in all with it: a home that had a beat whose answer got lost counts from what it knows and nothing twice
    void tell_use(Room &room, json &beat)
    {
        std::scoped_lock lock(room.told_mutex);

        for (const auto &[name, field] : use_of(room))
        {
            int64_t value = field->exchange(0);

            beat["usage"][name] = value;
            beat["total"][name] = room.told[name] += value;
        }
    }

    // A beat didn't arrive, or nobody knows: the next one says it again
    void keep_use(Room &room, const json &usage)
    {
        std::scoped_lock lock(room.told_mutex);

        for (const auto &[name, field] : use_of(room))
        {
            int64_t value = usage.value(name, int64_t(0));

            *field += value;
            room.told[name] -= value;
        }
    }

    // Each moment counts once, even if the regular count and the last one of a room meet
    void meter_room(Room &room)
    {
        int64_t now = clock_milliseconds();
        int64_t from = room.metered_at.exchange(now);

        if (from != 0 && now > from)
        {
            int64_t byte_seconds = static_cast<int64_t>(room.memory.load()) * (now - from) / 1000;

            if (room.remote_room)
            {
                room.beat_byte_seconds += byte_seconds;
            }
            else
            {
                ansekai::usage::meter().add_loop_memory(room.game_id, byte_seconds, true);
            }
        }
    }

    // A call that waited for the home of the game stops the tick for a trip over the network, the developer sees how often in the logs
    void tell_waits(Room &room)
    {
        int64_t calls = room.waited_calls.exchange(0);
        int64_t micros = room.waited_micros.exchange(0);

        if (calls == 0)
        {
            return;
        }

        std::scoped_lock lock(room.mutex);

        if (room.beat_logs.size() < kMaxWaitingLogsOfGame)
        {
            room.beat_logs.push_back({room.game_id, room.template_name, false,
                                      std::to_string(calls) + (calls == 1 ? " call" : " calls") + " waited for the server of the game, " + std::to_string(micros / 1000) +
                                          " ms in all. Writes and reads the room did before don't wait; the first read of a key, increments, versions, onlyIfAbsent, storage and rooms do"});
        }
    }

    // Rooms of other homes that ended here, the next beat tells their homes
    std::mutex ends_mutex;
    std::map<std::string, std::vector<json>> ends;

    // Keeps the time of every open room of this server, the work happens on the threads of the pool
    class Host
    {
    public:
        Host() : pool_(kThreads, {.queue = kQueue, .lane = kQueue / 4, .group = kQueue / 2, .running = 0, .lane_running = kThreadsOfGame}), timer_([this](std::stop_token stop) { schedule(stop); })
        {
        }

        // False once the server stops: a room that opened after the others were told would end without its stop
        bool start(std::shared_ptr<Room> room)
        {
            {
                std::unique_lock lock(rooms_mutex_);

                if (stopping_)
                {
                    return false;
                }

                rooms_.insert_or_assign(room->id, room);
            }

            std::scoped_lock lock(mutex_);

            // Threads of rooms that ended are joined here, they already left their loops
            std::erase_if(own_, [](const Own &own) { return own.room->finished.load(); });

            if (room->rate >= kOwnThreadRate && own_.size() < max_own_)
            {
                own_.push_back({room, std::jthread([this, room](std::stop_token stop) { run_own(room, stop); })});
                return true;
            }

            queue_.emplace(Clock::now(), std::move(room));
            wake_.notify_all();

            return true;
        }

        // No room starts from here on, these are the ones there are
        std::vector<std::shared_ptr<Room>> stop()
        {
            {
                std::unique_lock lock(rooms_mutex_);

                stopping_ = true;
            }

            return all();
        }

        std::shared_ptr<Room> find(const std::string &id)
        {
            std::shared_lock lock(rooms_mutex_);
            auto found = rooms_.find(id);

            return found != rooms_.end() ? found->second : nullptr;
        }

        std::vector<std::shared_ptr<Room>> of_game(const std::string &game_id)
        {
            std::shared_lock lock(rooms_mutex_);
            std::vector<std::shared_ptr<Room>> rooms;

            for (const auto &[id, room] : rooms_)
            {
                if (room->game_id == game_id)
                {
                    rooms.push_back(room);
                }
            }

            return rooms;
        }

        // Rooms this server runs for other homes, of one home or of all of them
        std::size_t remote(const std::string *home)
        {
            std::shared_lock lock(rooms_mutex_);

            return static_cast<std::size_t>(std::ranges::count_if(rooms_, [home](const auto &entry)
                                                                  { return entry.second->remote_room && !entry.second->finished && (!home || entry.second->home == *home); }));
        }

        std::vector<std::shared_ptr<Room>> all()
        {
            std::shared_lock lock(rooms_mutex_);
            std::vector<std::shared_ptr<Room>> rooms;

            for (const auto &[id, room] : rooms_)
            {
                rooms.push_back(room);
            }

            return rooms;
        }

        std::string give_ticket(const std::string &room, const std::string &player)
        {
            std::string ticket = ansekai::auth::random_token(24);
            std::scoped_lock lock(tickets_mutex_);
            auto now = Clock::now();

            // All of them live as long, so the oldest stand in front: the ones whose time is up go when new ones come
            while (!given_.empty() && given_.front().first < now)
            {
                forget_ticket(given_.front().second);
                given_.pop_front();
            }

            // A player has one for a room, asking again gives a new one in its place
            std::string &last = ticket_of_[{room, player}];

            if (!last.empty())
            {
                tickets_.erase(last);
            }

            last = ticket;
            tickets_[ticket] = {room, player, now + kTicketLife};
            given_.emplace_back(now + kTicketLife, ticket);

            return ticket;
        }

        std::optional<Ticket> take_ticket(const std::string &ticket)
        {
            std::scoped_lock lock(tickets_mutex_);
            auto found = tickets_.find(ticket);

            if (found == tickets_.end() || found->second.expires < Clock::now())
            {
                return std::nullopt;
            }

            Ticket taken = found->second;

            forget_ticket(ticket);

            return taken;
        }

        // A move that broke the rules: a line in the log, at most one a second for each player, the code of the room heard it already
        void cheat(Room &room, const ansekai::rooms::Report &report)
        {
            // The template says what suspicion is too much, the player is out at once and can join again like after any kick
            if (room.kick_suspicion && report.suspicion >= *room.kick_suspicion && room.room_kick(report.player))
            {
                log(room, false, std::format("kicked {} with a suspicion of {:.2f}", report.player, report.suspicion));
                keep_cheat(room, report, true);
                return;
            }

            auto &last = room.cheat_logged[report.player];

            if (Clock::now() - last < std::chrono::seconds(1))
            {
                return;
            }

            last = Clock::now();
            keep_cheat(room, report, false);

            // They count for the lines of the room like those of its code, a crowd of cheaters is no flood of the log. A room without a tick opens the
            // window of a second here
            if (Clock::now() - room.log_window >= std::chrono::seconds(1))
            {
                room.log_window = Clock::now();
                room.log_lines = 0;
            }

            if (room.log_lines++ >= kLogsInSecond)
            {
                return;
            }

            log(room, false, std::format("cheat: {} moved object {} past the rule of {} by {:.2f} m, suspicion {:.2f}", report.player, report.object, report.kind, report.by,
                                         report.suspicion));
        }

        // Objects whose prefab the template says nothing about: the developer reads it once for each
        void tell_unknown(Room &room)
        {
            std::vector<std::string> unknown;
            bool refused = false;

            {
                std::scoped_lock lock(room.mutex);

                unknown = room.sync.take_unknown();
                refused = room.sync.names_prefabs();
            }

            for (const std::string &prefab : unknown)
            {
                log(room, true, "the template says nothing about the synced object " + json(prefab).dump() + ": " +
                                    (refused ? "players can't make it" : "only its speed is checked, at 10 m/s, and no wall") +
                                    ". Name its shape and its speed in the settings of the template, under Synced objects");
            }
        }

        // A report for the panel, as JSON: the room, the player, what it broke, how far and how suspicious it is; failed says it was kicked
        void keep_cheat(Room &room, const ansekai::rooms::Report &report, bool kicked)
        {
            ansekai::logs::Line line{room.game_id, room.template_name, kicked,
                                     json{{"room", room.id}, {"player", report.player}, {"object", report.object}, {"kind", report.kind},
                                          {"by", std::round(report.by * 100) / 100}, {"suspicion", std::round(report.suspicion * 100) / 100}, {"kicked", kicked}}
                                         .dump()};

            if (room.remote_room)
            {
                std::scoped_lock lock(room.mutex);

                if (room.beat_cheats.size() < kMaxWaitingLogsOfGame)
                {
                    room.beat_cheats.push_back(std::move(line));
                }

                return;
            }

            std::scoped_lock lock(log_mutex_);

            if (cheats_of_[line.game_id]++ < kMaxWaitingLogsOfGame && cheats_.size() < kMaxWaitingLogs)
            {
                cheats_.push_back(std::move(line));
            }
        }

        std::vector<ansekai::logs::Line> take_cheats()
        {
            std::scoped_lock lock(log_mutex_);

            cheats_of_.clear();

            return std::exchange(cheats_, {});
        }

        void log(Room &room, bool failed, std::string message)
        {
            if (room.remote_room)
            {
                std::scoped_lock lock(room.mutex);

                if (room.beat_logs.size() < kMaxWaitingLogsOfGame)
                {
                    room.beat_logs.push_back({room.game_id, room.template_name, failed, std::move(message)});
                }

                return;
            }

            std::scoped_lock lock(log_mutex_);

            if (logs_of_[room.game_id]++ < kMaxWaitingLogsOfGame && logs_.size() < kMaxWaitingLogs)
            {
                logs_.push_back({room.game_id, room.template_name, failed, std::move(message)});
            }
        }

        std::vector<ansekai::logs::Line> take_logs()
        {
            std::scoped_lock lock(log_mutex_);

            logs_of_.clear();

            return std::exchange(logs_, {});
        }

        // The rooms of each game and their players
        std::map<std::string, ansekai::rooms::Count> counts()
        {
            std::vector<std::shared_ptr<Room>> running;
            std::map<std::string, ansekai::rooms::Count> counted;

            {
                std::shared_lock lock(rooms_mutex_);

                for (const auto &[id, room] : rooms_)
                {
                    running.push_back(room);
                }
            }

            for (const auto &room : running)
            {
                auto &count = counted[room->game_id];

                count.rooms++;
                count.players += static_cast<int64_t>(room->room_players().size());
            }

            return counted;
        }

    private:
        // A fast room on a thread of its own, the pool and the other rooms can't push its ticks late
        struct Own
        {
            std::shared_ptr<Room> room;
            std::jthread thread;
        };

        void run_own(const std::shared_ptr<Room> &room, std::stop_token stop);
        void schedule(std::stop_token stop);
        void work_in_turn(const std::shared_ptr<Room> &room, const std::string &game);

        // Is there something a room ends for: it was closed, its time is up or the server takes a new release
        static bool ends_now(Room &room)
        {
            std::scoped_lock lock(room.mutex);

            if (room.closing || Clock::now() >= room.closes_at)
            {
                return true;
            }

            auto updating = ansekai::network::updating::state();

            return updating.active && (room.connected.empty() || wall_seconds() * 1000 >= static_cast<double>(updating.deadline));
        }

        // The log says once a minute for all rooms of a game that they take too long
        bool tells_slow(const std::string &game)
        {
            std::scoped_lock lock(log_mutex_);
            auto now = Clock::now();

            std::erase_if(slow_told_, [now](const auto &entry) { return now - entry.second > kTellSlowEvery; });

            return slow_told_.emplace(game, now).second;
        }

        void work(const std::shared_ptr<Room> &room);
        void step(const std::shared_ptr<Room> &room, const Tick &tick);
        void finish(const std::shared_ptr<Room> &room, const std::string &reason, const std::string &result);

        std::mutex mutex_;
        std::condition_variable_any wake_;
        std::multimap<Clock::time_point, std::shared_ptr<Room>> queue_;

        // The network threads look rooms up all the time and never wait behind the scheduler for it
        mutable std::shared_mutex rooms_mutex_;
        bool stopping_ = false; // The server stops, the lock above holds for it too
        std::unordered_map<std::string, std::shared_ptr<Room>> rooms_;

        // A ticket is gone, the lock of the tickets is held
        void forget_ticket(const std::string &ticket)
        {
            auto found = tickets_.find(ticket);

            if (found == tickets_.end())
            {
                return;
            }

            if (auto last = ticket_of_.find({found->second.room, found->second.player}); last != ticket_of_.end() && last->second == ticket)
            {
                ticket_of_.erase(last);
            }

            tickets_.erase(found);
        }

        std::mutex tickets_mutex_;
        std::unordered_map<std::string, Ticket> tickets_;
        std::map<std::pair<std::string, std::string>, std::string> ticket_of_; // Of a room and a player
        std::deque<std::pair<Clock::time_point, std::string>> given_;          // By the end of their time, a used one stays until then

        std::mutex log_mutex_;
        std::unordered_map<std::string, Clock::time_point> slow_told_;
        std::vector<ansekai::logs::Line> logs_;
        std::unordered_map<std::string, std::size_t> logs_of_; // Lines of each game among them, one game can't push the others out
        std::unordered_map<std::string, std::size_t> cheats_of_;
        std::vector<ansekai::logs::Line> cheats_; // Reports of cheats of the rooms of this server for the panel, under the log mutex

        ansekai::core::Allowance held_; // Shared threads the rooms of a game hold, work and waits together
        ansekai::core::ThreadPool pool_;
        std::vector<Own> own_;
        std::size_t max_own_ = std::max(2u, std::thread::hardware_concurrency()); // More would fight for the cores, the rest share the pool
        std::jthread timer_;
    };

    Host &host()
    {
        static Host value;

        return value;
    }

    // A room without a tick only hears its players, it still looks at them often
    Clock::duration period_of(const Room &room)
    {
        auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / room.rate));

        return room.quiet ? std::min(period, std::chrono::duration_cast<Clock::duration>(kQuietCheck)) : period;
    }

    void Host::schedule(std::stop_token stop)
    {
        std::unique_lock lock(mutex_);

        while (!stop.stop_requested())
        {
            if (queue_.empty())
            {
                wake_.wait(lock, stop, [this] { return !queue_.empty(); });
                continue;
            }

            auto first = queue_.begin();
            Clock::time_point due = first->first;

            if (due > Clock::now())
            {
                wake_.wait_until(lock, stop, due, [this, due] { return !queue_.empty() && queue_.begin()->first < due; });
                continue;
            }

            auto room = first->second;

            queue_.erase(first);

            if (room->finished)
            {
                continue;
            }

            // Each game is a lane of the pool: the threads take the rooms of the games in turn, the rooms of one game wait behind each other.
            // The game of a remote room is what its home says, so all it names share the part of the queue one home has
            ansekai::core::Lane lane{room->remote_room ? "home " + room->home + " " + room->game_id : room->game_id, room->remote_room ? "home " + room->home : room->game_id};

            if (!room->busy.exchange(true) && !pool_.submit(lane, [this, room, game = lane.name] { work_in_turn(room, game); }))
            {
                room->busy = false;
            }

            Clock::duration period = period_of(*room);
            Clock::time_point next = due + period;

            // A server that fell behind doesn't try to catch up, those ticks are gone
            queue_.emplace(next < Clock::now() ? Clock::now() + period : next, std::move(room));
        }
    }

    void Host::run_own(const std::shared_ptr<Room> &room, std::stop_token stop)
    {
        Clock::time_point next = Clock::now();

        while (!stop.stop_requested() && !room->finished)
        {
            // Sleep through most of the wait and stay awake for its end, a sleep alone wakes up to a millisecond late
            if (next - Clock::now() > kSpin)
            {
                std::this_thread::sleep_until(next - kSpin);
            }

            while (Clock::now() < next)
            {
                std::this_thread::yield();
            }

            if (!room->busy.exchange(true))
            {
                work(room);
            }

            Clock::duration period = period_of(*room);

            next += period;

            // Like the pool, a late room doesn't try to catch up
            if (next < Clock::now())
            {
                next = Clock::now() + period;
            }
        }
    }

    // One step is one transaction, like a step of a loop
    void Host::step(const std::shared_ptr<Room> &room, const Tick &tick)
    {
        std::optional<Transaction> transaction;
        std::optional<ansekai::realtime::HeldChanges> changes;
        Tick running = tick;

        running.before_data = [&]
        {
            transaction.emplace(ansekai::db::thread_connection(), ansekai::plugins::step_limits(tick.phase));
            changes.emplace();
        };

        TickResult result = room->machine->step(running);

        if (result.outcome == Outcome::Done && transaction)
        {
            try
            {
                transaction->commit();
                changes->release();
            }
            catch (const DatabaseError &error)
            {
                result.outcome = Outcome::Crashed;
                result.error = "the database refused the changes";
                result.waited_for_data = error.passes();
            }
        }

        changes.reset();
        transaction.reset();

        bool crashed = result.outcome != Outcome::Done && result.outcome != Outcome::Failed;
        bool late = tick.phase == "tick" && (result.outcome == Outcome::TimedOut || std::chrono::microseconds(result.micros) > tick.budget);

        if (room->remote_room)
        {
            room->beat_late += late ? 1 : 0;
            room->beat_ticks += tick.phase == "tick" ? 1 : 0;
            room->beat_errors += crashed ? 1 : 0;
            room->beat_micros += result.micros;
            room->beat_cpu_micros += result.cpu_micros;
        }
        else
        {
            ansekai::usage::meter().add_tick(room->game_id, crashed, result.micros, result.cpu_micros, tick.phase == "tick", true);
        }

        // A room of a game of another server counts for this server here, and for its game on the home that hears the beat
        if (tick.phase == "tick")
        {
            ansekai::metrics::tick(room->remote_room ? std::string() : room->game_id, std::chrono::microseconds(result.micros), late, crashed);
        }
        room->memory = room->machine->memory() + room->history->memory() + room->replica.memory() + (room->world ? room->world->memory() : 0);

        if (Clock::now() - room->log_window >= std::chrono::seconds(1))
        {
            room->log_window = Clock::now();
            room->log_lines = 0;
        }

        for (std::string &line : result.logs)
        {
            if (room->log_lines++ < kLogsInSecond)
            {
                log(*room, false, std::move(line));
            }
        }

        if (result.outcome == Outcome::Failed && room->log_lines++ < kLogsInSecond)
        {
            log(*room, false, "fail: " + result.code);
        }

        if (!crashed)
        {
            room->strikes = 0;
            return;
        }

        if (room->log_lines++ < kLogsInSecond)
        {
            log(*room, true, result.error);
        }

        // A database that is slow or away, or data another run holds, is no bug of the code: the step is lost and the room goes on
        if (result.waited_for_data)
        {
            return;
        }

        if (result.outcome == Outcome::OutOfMemory || ++room->strikes >= kMaxStrikes)
        {
            std::scoped_lock lock(room->mutex);

            room->closing = true;
            room->close_reason = "error: " + result.error;
        }
    }

    // The players hear it, the record says why, and the room is gone from this server
    void Host::finish(const std::shared_ptr<Room> &room, const std::string &reason, const std::string &result)
    {
        json closed = {{"reason", reason}, {"result", ansekai::core::parse_json(result)}};
        std::string text = json{{"event", "room.closed"}, {"reason", reason}, {"result", closed["result"]}}.dump();
        std::string bytes = event_bytes("room.closed", closed);

        for (const auto &[channel, binary] : room->targets())
        {
            room->deliver(channel, binary, binary ? bytes : text);
        }

        drop_sessions(room->id, room->room_players());
        meter_room(*room);
        room->machine.reset();
        room->finished = true;

        {
            std::unique_lock lock(rooms_mutex_);

            rooms_.erase(room->id);
        }

        log(*room, false, "closed: " + reason);

        // The home keeps the record of a room of another server, the last beat of the room carries the end
        if (room->remote_room)
        {
            json end = {{"id", room->id}, {"reason", reason}, {"result", ansekai::core::parse_json(result)}};

            tell_waits(*room);

            {
                std::scoped_lock lock(room->mutex);

                end["logs"] = json::array();

                for (auto &line : std::exchange(room->beat_logs, {}))
                {
                    end["logs"].push_back({{"failed", line.failed}, {"message", std::move(line.message)}});
                }

                end["cheats"] = json::array();

                for (auto &line : std::exchange(room->beat_cheats, {}))
                {
                    end["cheats"].push_back({{"failed", line.failed}, {"message", std::move(line.message)}});
                }
            }

            tell_use(*room, end);

            std::scoped_lock lock(ends_mutex);

            ends[room->home].push_back(std::move(end));

            return;
        }

        try
        {
            ansekai::db::thread_connection().query("UPDATE rooms SET open = false, closed_at = now(), close_reason = $2, result = $3::jsonb, players = 0 WHERE id = $1",
                                                   {room->id, reason, result});
        }
        catch (const std::exception &error)
        {
            std::cerr << "room close failed: " << error.what() << std::endl;
        }
    }

    // A step on a shared thread, as far as the rooms of the game still have time there; a room that opens or ends always gets its turn, and one that
    // had none for a while goes before the busy ones. What its players sent waits in the room
    void Host::work_in_turn(const std::shared_ptr<Room> &room, const std::string &game)
    {
        if (!held_.left(game, int64_t{room->budget_ms} * 1000, Clock::now() - room->last_turn > kQuietTurn) && room->started && !ends_now(*room))
        {
            if (tells_slow(game))
            {
                log(*room, true, "the rooms of the game take more time than the plan gives them in a second, their ticks come late");
            }

            room->busy = false;
            return;
        }

        Clock::time_point from = Clock::now();

        room->last_turn = from;
        work(room);
        held_.spend(game, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - from).count());
    }

    void Host::work(const std::shared_ptr<Room> &room)
    {
        ansekai::usage::cpu::Scope cpu(room->game_id);

        // Its world and its synced objects work for the game too, not only its code
        ansekai::core::crashes::Running running(room->game_id, room->access.account);

        try
        {
            if (!room->started)
            {
                room->started = true;

                if (ansekai::core::crashes::resting(room->game_id, room->access.account))
                {
                    log(*room, true, ansekai::core::crashes::kRests);
                    finish(room, std::string("error: ") + ansekai::core::crashes::kRests, "null");
                    room->busy = false;
                    return;
                }

                // The world and the history are there before the code, the code of the start can already cast and record bodies
                if (room->world_shapes)
                {
                    room->world = std::make_unique<ansekai::worlds::RoomWorld>(room->world_shapes);

                    // Its objects that move are objects of the server, every client hears of them when it says hello
                    std::scoped_lock lock(room->mutex);

                    room->sync.add_world(*room->world);
                }

                room->history = std::make_unique<ansekai::plugins::history::History>(room->rate);
                room->history->begin(wall_seconds());
                room->machine = std::make_unique<LoopMachine>(room->access, room->template_name, *room->bytecode, room.get());

                if (!room->machine->error().empty())
                {
                    log(*room, true, room->machine->error());
                    finish(room, "error: " + room->machine->error(), "null");
                    room->busy = false;
                    return;
                }

                room->quiet = !room->machine->has("tick");
                room->memory = room->machine->memory() + room->history->memory() + room->replica.memory() + (room->world ? room->world->memory() : 0);
                room->metered_at = clock_milliseconds();
                log(*room, false, "opened");
                step(room, {.phase = "start", .player = "", .message = "", .budget = kStartBudget});
            }

            // Players that went away without saying so leave now, and those whose line died without a word: their socket closes too
            std::vector<Event> events;
            std::vector<std::string> silent;
            bool someone = false;

            {
                std::scoped_lock lock(room->mutex);

                room->take_inbox();

                for (auto entry = room->connected.begin(); entry != room->connected.end();)
                {
                    auto heard = room->heard.find(entry->first);
                    bool lost = heard != room->heard.end() && Clock::now() - heard->second > kSilentFor;

                    if (entry->second.expired() || lost)
                    {
                        if (lost)
                        {
                            silent.push_back(entry->first);
                        }

                        std::string player = (entry++)->first;

                        room->gone(player);
                    }
                    else
                    {
                        ++entry;
                    }
                }

                while (!room->events.empty() && events.size() < kEventsInStep)
                {
                    room->took(room->events.front());
                    events.push_back(std::move(room->events.front()));
                    room->events.pop_front();
                }

                someone = !room->connected.empty();

                if (someone)
                {
                    room->empty_since = Clock::now();
                }
            }

            if (!silent.empty())
            {
                drop_sessions(room->id, silent);
            }

            int playing = 0;
            std::size_t ran = 0;
            auto events_started = Clock::now();

            for (; ran < events.size() && (ran == 0 || Clock::now() - events_started < kEventsTime); ran++)
            {
                const Event &event = events[ran];

                if (room->machine && room->machine->has(event.phase))
                {
                    step(room, {.phase = event.phase, .player = event.player, .message = event.message, .budget = kEventBudget});
                }

                playing += event.phase == "join" || event.phase == "leave" ? 1 : 0;
            }

            // What didn't fit goes back in front, in its order, for the next step
            if (ran < events.size())
            {
                std::scoped_lock lock(room->mutex);

                for (std::size_t index = ran; index < events.size(); index++)
                {
                    room->messages += events[index].phase == "message" ? 1 : 0;
                    room->message_bytes += events[index].phase == "message" ? events[index].message.size() : 0;
                    room->messages_of[events[index].player] += events[index].phase == "message" ? 1 : 0;
                    room->cheats_waiting += events[index].phase == "cheat" ? 1 : 0;
                }

                std::erase_if(room->messages_of, [](const auto &entry) { return entry.second == 0; });
                room->events.insert(room->events.begin(), std::make_move_iterator(events.begin() + static_cast<std::ptrdiff_t>(ran)), std::make_move_iterator(events.end()));
            }

            // The count of the record only changes with the players
            if (playing > 0 && !room->remote_room)
            {
                // The next player that comes or goes writes it again, a database that is away ends no room
                try
                {
                    ansekai::db::thread_connection().query("UPDATE rooms SET players = $2 WHERE id = $1", {room->id, std::to_string(room->room_players().size())});
                }
                catch (const DatabaseError &error)
                {
                    std::cerr << "the players of a room weren't counted: " << error.what() << std::endl;
                }
            }

            std::string reason;
            std::string result = "null";

            {
                std::scoped_lock lock(room->mutex);

                if (room->closing)
                {
                    reason = room->close_reason;
                    result = room->close_result;
                }
                else if (Clock::now() >= room->closes_at)
                {
                    reason = "lifetime";
                }
                else if (room->empty_close && Clock::now() - room->empty_since >= *room->empty_close)
                {
                    reason = "empty";
                }
                else if (auto updating = ansekai::network::updating::state(); updating.active &&
                         (wall_seconds() * 1000 >= static_cast<double>(updating.deadline) || Clock::now() - room->empty_since >= ansekai::network::updating::empty_close()))
                {
                    // The server takes a new release: an empty room ends after a while, the rest at the deadline
                    reason = "update";
                }
            }

            if (!reason.empty())
            {
                if (room->machine && room->machine->has("stop"))
                {
                    step(room, {.phase = "stop", .player = "", .message = "", .budget = kStartBudget});
                }

                finish(room, reason, result);
                room->busy = false;
                return;
            }

            if (Clock::now() - room->pinged_at >= kPingEvery)
            {
                room->pinged_at = Clock::now();
                room->ping_players();
            }

            // Every tick has a frame of the history, a room without a tick gets one each time it looks at its players
            room->history->begin(wall_seconds());

            if (room->machine && room->machine->has("tick"))
            {
                Clock::time_point now = Clock::now();
                double seconds = std::chrono::duration<double>(now - room->last_tick).count();

                room->last_tick = now;
                step(room, {.phase = "tick", .player = "", .message = "",
                            .seconds = seconds,
                            .count = room->ticks++,
                            .rate = room->rate,
                            .budget = std::min(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::duration<double>(0.5 / room->rate)), kMaxTickBudget)});
            }
            else if (room->machine && room->machine->waiting())
            {
                // No tick comes that would bring handlers the answer they wait for
                step(room, {.phase = "wait", .player = "", .message = "", .budget = kEventBudget});
            }

            for (const auto &report : room->sync_step())
            {
                cheat(*room, report);
            }

            tell_unknown(*room);

            room->sync_state();

            // A room without a tick still steps often while it has synced objects, their moves wait for a step
            {
                std::scoped_lock lock(room->mutex);

                room->quiet = room->machine && !room->machine->has("tick") && room->sync.idle(wall_seconds());
            }
        }
        catch (const std::exception &error)
        {
            finish(room, std::string("error: ") + error.what(), "null");
        }

        room->busy = false;
    }

    ansekai::plugins::Bytecode compiled(Database &database, const std::string &template_id, int version)
    {
        return ansekai::plugins::compiled(std::format("room {} {}", template_id, version), [&]() -> std::optional<std::string>
        {
            auto rows = database.query("SELECT source FROM room_template_versions WHERE template_id = $1 AND version = $2", {template_id, std::to_string(version)});

            return rows.empty() ? std::nullopt : rows.front()[0];
        });
    }

    // room:<room>:<player>, the game of a socket of a room
    std::optional<std::pair<std::string, std::string>> socket_target(const std::string &socket_game)
    {
        if (!socket_game.starts_with(ansekai::rooms::kSocketPrefix))
        {
            return std::nullopt;
        }

        std::string rest = socket_game.substr(ansekai::rooms::kSocketPrefix.size());
        auto split = rest.find(':');

        if (split == std::string::npos)
        {
            return std::nullopt;
        }

        return std::pair(rest.substr(0, split), rest.substr(split + 1));
    }

    // The server of a region that opens a room now: this one when it is of the region, a member of it otherwise
    std::optional<std::string> server_in(Database &database, const std::string &region, const std::string &game_id)
    {
        auto settings = ansekai::site::settings();

        if (region == settings->region && !ansekai::network::updating::state().active)
        {
            return settings->node_name;
        }

        return ansekai::rooms::network::pick(database, region, game_id);
    }

    // Where a room runs and in which region: a region whose servers all update hands it to the next region the game picked,
    // never to one it didn't pick; a region that is down keeps its players waiting like before
    std::expected<std::pair<std::string, std::string>, std::string> place(Database &database, const std::vector<std::string> &regions, const std::string &region, const std::string &game_id)
    {
        if (auto server = server_in(database, region, game_id))
        {
            return std::pair(*server, region);
        }

        bool updating = false;

        for (const json &listed : ansekai::rooms::network::regions(database))
        {
            updating = updating || (listed.value("name", std::string()) == region && listed.value("healthy", 0) > 0 && listed.value("open", 0) == 0);
        }

        if (!updating)
        {
            return std::unexpected("region_unavailable");
        }

        for (const std::string &other : regions)
        {
            if (other == region)
            {
                continue;
            }

            if (auto server = server_in(database, other, game_id))
            {
                return std::pair(*server, other);
            }
        }

        return std::unexpected("region_updating");
    }

} // namespace

/**
 * The regions a game opens rooms in
 */
std::vector<std::string> ansekai::rooms::regions_of(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT array_to_json(g.room_regions)::text, u.plan, u.id FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id});

    if (rows.empty())
    {
        return {};
    }

    json picked = ansekai::core::parse_json(*rows.front()[0]);
    auto plan = ansekai::auth::plan_or_free(*rows.front()[1]);
    bool every = ansekai::usage::rules_of(database, *rows.front()[2]).extra_regions.contains(game_id);
    std::vector<std::string> regions;

    // A plan that went down keeps the first regions it still allows
    for (const json &region : picked.is_array() ? picked : json::array())
    {
        if (region.is_string() && (every || static_cast<int>(regions.size()) < plan.max_room_regions))
        {
            regions.push_back(region.get<std::string>());
        }
    }

    if (regions.empty())
    {
        regions.push_back(ansekai::site::settings()->region);
    }

    return regions;
}

/**
 * Does a Solo game open rooms in every region
 */
bool ansekai::rooms::extra_regions(Database &database, const std::string &game_id)
{
    auto owner = database.query("SELECT owner_id FROM games WHERE id = $1", {game_id});

    return !owner.empty() && ansekai::usage::rules_of(database, *owner.front()[0]).extra_regions.contains(game_id);
}

namespace
{
    // Rooms that took their place a moment ago, a plugin that opens one may not have committed its row yet and no other thread sees it
    struct Placed
    {
        std::string id;
        Clock::time_point until;
    };

    std::mutex placed_mutex;
    std::map<std::string, std::vector<Placed>> placed; // By game

    // The place counts while its opening lives: the record is there for everybody by then, or was never saved
    class Place
    {
    public:
        Place(std::string game_id, std::string id) : game_id_(std::move(game_id)), id_(std::move(id))
        {
        }

        ~Place()
        {
            std::scoped_lock lock(placed_mutex);

            if (auto found = placed.find(game_id_); found != placed.end())
            {
                std::erase_if(found->second, [this](const Placed &room) { return room.id == id_; });
            }
        }

        Place(const Place &) = delete;
        Place &operator=(const Place &) = delete;

    private:
        std::string game_id_;
        std::string id_;
    };

    // The id of a new room when the game has a place for it, empty when it has none. The home of a game opens all of its rooms, so this process counts
    // them: a lock in the database would last as long as the plugin that opens the room runs
    std::string take_place(Database &database, const std::string &game_id, int max_rooms)
    {
        static std::array<std::mutex, 64> lines;

        std::scoped_lock line(lines[std::hash<std::string>{}(game_id) % lines.size()]);
        std::string ids = "{";

        {
            std::scoped_lock lock(placed_mutex);

            for (auto entry = placed.begin(); entry != placed.end();)
            {
                std::erase_if(entry->second, [now = Clock::now()](const Placed &room) { return room.until < now; });
                entry = entry->second.empty() ? placed.erase(entry) : std::next(entry);
            }

            if (auto found = placed.find(game_id); found != placed.end())
            {
                for (const Placed &room : found->second)
                {
                    ids += (ids.size() > 1 ? "," : "") + room.id;
                }
            }
        }

        auto counted = database.query("SELECT (SELECT count(*) FROM rooms WHERE game_id = $1 AND open) + "
                                      "(SELECT count(*) FROM unnest($2::uuid[]) AS place WHERE NOT EXISTS (SELECT 1 FROM rooms WHERE id = place)), gen_random_uuid()",
                                      {game_id, ids + "}"});

        if (std::stoi(*counted.front()[0]) >= max_rooms)
        {
            return "";
        }

        std::scoped_lock lock(placed_mutex);

        placed[game_id].push_back({*counted.front()[1], Clock::now() + kPlaceHeld});

        return *counted.front()[1];
    }

    // How far a start is
    struct Start
    {
        std::optional<Clock::time_point> began;                     // Empty while it stands in line behind others
        std::optional<std::pair<std::string, std::string>> close;   // Somebody ended the room before it ran here: why, and with which result
    };

    // Rooms whose start isn't over
    std::mutex starts_mutex;
    std::condition_variable start_over;                  // One is over or began
    std::map<std::string, Start> starting;               // By room
    std::map<std::string, Clock::time_point> slow_until; // Lines a run waited for in vain, the next ones of that game don't wait for them

    // A room is on its way from before anybody can see its record until its start is over, whatever way that ends. Who comes for it meanwhile waits a moment
    class OnItsWay
    {
    public:
        explicit OnItsWay(std::string id) : id_(std::move(id))
        {
            std::scoped_lock lock(starts_mutex);

            starting[id_];
        }

        ~OnItsWay()
        {
            static_cast<void>(over());
        }

        // Its turn in line came
        void begins()
        {
            {
                std::scoped_lock lock(starts_mutex);

                if (auto found = starting.find(id_); found != starting.end())
                {
                    found->second.began = Clock::now();
                }
            }

            start_over.notify_all();
        }

        // The start is over. Gives what somebody wanted of the room meanwhile
        std::optional<std::pair<std::string, std::string>> over()
        {
            std::optional<std::pair<std::string, std::string>> close;

            {
                std::scoped_lock lock(starts_mutex);
                auto found = starting.find(id_);

                if (found == starting.end())
                {
                    return std::nullopt;
                }

                close = std::move(found->second.close);
                starting.erase(found);
            }

            start_over.notify_all();

            return close;
        }

        OnItsWay(const OnItsWay &) = delete;
        OnItsWay &operator=(const OnItsWay &) = delete;

    private:
        std::string id_;
    };

    // A room on its way: it runs here, or on the server of its region with what that needs to know
    struct Opening
    {
        std::string id;
        std::string game_id;
        std::string template_name;
        std::unique_ptr<Place> place;
        std::unique_ptr<OnItsWay> on_its_way; // Until the start is over, or the run that opened it is undone
        std::shared_ptr<Room> room; // Empty for one that runs elsewhere
        std::string node;
        json spec;
        std::chrono::milliseconds patience{0};
        bool closed = false; // The code that opened it closed it again

        bool has_world() const
        {
            return spec.is_object() && spec.contains("world");
        }

        // The starts of a game on one server stand in a line of their own. The ones with a world may take a minute, they stand apart from those without
        std::string line() const
        {
            return game_id + "|" + server();
        }

        // Whose places the line takes: a few for each server, and as many for the starts with a world
        std::string server() const
        {
            return node + (has_world() ? "|world" : "");
        }
    };

    // Rooms that one run of code opened in its transaction, they start once it is saved. The code can add players to them and close them until then
    struct Batch
    {
        std::vector<std::shared_ptr<Opening>> openings;
        std::optional<Clock::time_point> give_up; // The run ends then
    };

    thread_local std::weak_ptr<Batch> t_batch;

    std::shared_ptr<Opening> opening_here(const std::string &room_id, const std::string &game_id)
    {
        if (auto batch = t_batch.lock())
        {
            for (const auto &opening : batch->openings)
            {
                if (opening->id == room_id && opening->game_id == game_id)
                {
                    return opening;
                }
            }
        }

        return nullptr;
    }

    // Close the record of a room that didn't start. One whose server told of it meanwhile runs after all, only the answer to the start got lost
    bool close_record(Database &database, const std::string &id, const std::string &reason, const std::string &result = "null")
    {
        return !database.query("UPDATE rooms SET open = false, closed_at = now(), close_reason = $2, result = $3::jsonb, players = 0 "
                               "WHERE id = $1 AND open AND beat_at <= created_at RETURNING 1",
                               {id, reason, result})
                    .empty();
    }

    // Wait for the start of a room on another server, false when it takes longer than this
    bool wait_for_start(const std::string &room_id, Clock::time_point until)
    {
        std::unique_lock lock(starts_mutex);

        return start_over.wait_until(lock, until, [&room_id] { return !starting.contains(room_id); });
    }

    // Wait for a room that is on its way: a moment while it starts, and a little longer while others are in front of it
    void wait_for_room(const std::string &room_id, std::chrono::seconds in_line)
    {
        auto asked = Clock::now();
        std::unique_lock lock(starts_mutex);

        for (auto found = starting.find(room_id); found != starting.end(); found = starting.find(room_id))
        {
            auto until = found->second.began ? std::max(asked, *found->second.began) + kStartWait : asked + in_line;

            if (Clock::now() >= until)
            {
                return;
            }

            start_over.wait_until(lock, until);
        }
    }

    // The start of a room is over, whoever closed it meanwhile has that done now. One on another server hears it with its first beat, the record says it
    void start_is_over(const Opening &opening)
    {
        if (auto wanted = opening.on_its_way->over(); wanted && opening.room)
        {
            ansekai::rooms::close(opening.game_id, opening.id, wanted->first, wanted->second);
        }
    }

    // Who joins a room that takes longer to start holds a thread of the requests: a few do, the others hear that the server is busy and ask again
    class Seat
    {
    public:
        explicit Seat(std::string game_id) : game_id_(std::move(game_id))
        {
            std::scoped_lock lock(starts_mutex);
            int &of_game = seats[game_id_];

            free_ = of_game < kSeatsOfGame && seats_taken < kSeats;
            of_game += free_ ? 1 : 0;
            seats_taken += free_ ? 1 : 0;

            if (of_game == 0)
            {
                seats.erase(game_id_);
            }
        }

        ~Seat()
        {
            std::scoped_lock lock(starts_mutex);

            if (free_)
            {
                seats_taken--;

                if (--seats[game_id_] == 0)
                {
                    seats.erase(game_id_);
                }
            }
        }

        Seat(const Seat &) = delete;
        Seat &operator=(const Seat &) = delete;

        explicit operator bool() const
        {
            return free_;
        }

    private:
        static inline std::map<std::string, int> seats; // By game, under starts_mutex like the ones in all
        static inline int seats_taken = 0;

        std::string game_id_;
        bool free_ = false;
    };

    // Servers that didn't answer the last close or add of a game, by both, and until when the game leaves them alone. Of its own: one game must not make a
    // server count as silent for the others, and what a server is slow with otherwise says nothing about these
    class Unanswered
    {
    public:
        static bool may_ask(const std::string &node, const std::string &game_id)
        {
            std::scoped_lock lock(mutex_);

            std::erase_if(until_, [now = Clock::now()](const auto &entry) { return entry.second <= now; });

            return !until_.contains(node + "|" + game_id);
        }

        static void asked(const std::string &node, const std::string &game_id, bool answered)
        {
            if (!answered)
            {
                std::scoped_lock lock(mutex_);

                until_[node + "|" + game_id] = Clock::now() + kLeaveAlone;
            }
        }

    private:
        static inline std::mutex mutex_;
        static inline std::map<std::string, Clock::time_point> until_;
    };

    // Tell a server now that a room of it is to end. Nobody waits for that, and one that doesn't answer isn't asked for each room: the request is in the record,
    // the next beat of that server carries it
    void ask_to_close(const std::string &node, const std::string &game_id, const std::string &room_id, const std::string &reason)
    {
        static ansekai::core::ThreadPool pool(kClosers, {.queue = 1024, .lane = 256, .group = 512, .running = kClosersOfNode, .lane_running = 1});

        static_cast<void>(pool.submit(ansekai::core::Lane{node + "|" + game_id, node}, [node, game_id, room_id, reason]
        {
            try
            {
                if (Unanswered::may_ask(node, game_id))
                {
                    auto answer = ansekai::rooms::network::call(node, "/api/network/rooms/close", {{"room", room_id}, {"reason", reason}}, kAskWait);

                    Unanswered::asked(node, game_id, answer || answer.error().status != 0);
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "the server " << node << " hears with its next beat that a room is to end: " << error.what() << std::endl;
            }
        }));
    }

    // Start a room whose record is there for everybody, the error is a code for the caller
    std::expected<void, std::string> start_opening(const Opening &opening)
    {
        if (opening.room)
        {
            return host().start(opening.room) ? std::expected<void, std::string>() : std::unexpected("region_updating");
        }

        // One that didn't answer a start isn't asked again for each of the others, they would all wait as long
        if (ansekai::rooms::network::is_quiet(opening.node, opening.game_id))
        {
            return std::unexpected("region_unavailable");
        }

        auto started = ansekai::rooms::network::call(opening.node, "/api/network/rooms/start", opening.spec, opening.patience);
        bool answered = started || started.error().status != 0;

        // A server that had the start of a room with a big world and isn't done in a minute says nothing about the rooms of others: only this game leaves it alone
        if (!answered && opening.has_world() && started.error().may_have_run)
        {
            ansekai::rooms::network::set_quiet(opening.node, true, opening.game_id);
        }
        else
        {
            ansekai::network::homes::asked(opening.node, answered);
            ansekai::rooms::network::set_quiet(opening.node, !answered);
        }

        if (started)
        {
            return {};
        }

        const json &body = started.error().body;

        return std::unexpected(body.is_object() && body.contains("error") && body["error"].is_string() ? body["error"].get<std::string>() : "region_unavailable");
    }

    // The transaction that opened the room is saved and the code has its id already, so what goes wrong here is told in the logs of the game
    void start_saved(const Opening &opening, bool possible = true)
    {
        try
        {
            auto started = possible ? start_opening(opening) : std::unexpected(std::string("region_unavailable"));

            if (started)
            {
                return;
            }

            auto &database = ansekai::db::thread_connection();

            if (close_record(database, opening.id, opening.room ? "the server stopped" : "the server of the region refused it"))
            {
                ansekai::logs::write(database, "room", {{opening.game_id, opening.template_name, true, "a room didn't start: " + started.error()}});
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "the room " << opening.id << " didn't start: " << error.what() << std::endl;
        }
    }

    // A server that hangs holds a few of these threads and not the one of the request
    ansekai::core::ThreadPool &starters(bool with_world)
    {
        static ansekai::core::ThreadPool rooms(kStarters, {.queue = 4096, .lane = 256, .group = 1024, .running = kStartersOfNode, .lane_running = kStartersOfGame});
        static ansekai::core::ThreadPool worlds(kWorldStarters, {.queue = 4096, .lane = 256, .group = 1024, .running = kWorldStartersOfNode, .lane_running = 1});

        return with_world ? worlds : rooms;
    }

    // The rooms of a run start side by side, those of other servers on threads of their own
    void start_batch(const Batch &batch)
    {
        for (const auto &opening : batch.openings)
        {
            if (opening->closed || opening->room)
            {
                if (!opening->closed)
                {
                    opening->on_its_way->begins();
                    start_saved(*opening);
                }

                start_is_over(*opening);
                continue;
            }

            auto start = [opening](bool possible)
            {
                opening->on_its_way->begins();
                start_saved(*opening, possible);
                start_is_over(*opening);
            };

            if (!starters(opening->has_world()).submit(ansekai::core::Lane{opening->line(), opening->server()}, [start] { start(true); }))
            {
                start(false);
            }
        }
    }

    // Who hears the id of a room from this run finds it running: one wait for all of them, short, and not longer than the run may take
    void wait_for_batch(const Batch &batch)
    {
        auto most = Clock::now() + kStartWait;
        auto until = std::min(most, batch.give_up.value_or(Clock::time_point::max()));

        for (const auto &opening : batch.openings)
        {
            if (opening->closed || opening->room)
            {
                continue;
            }

            {
                std::scoped_lock lock(starts_mutex);

                std::erase_if(slow_until, [now = Clock::now()](const auto &entry) { return entry.second < now; });

                if (slow_until.contains(opening->line()))
                {
                    continue;
                }
            }

            // A run that had no time left says nothing about the line, and neither does a room behind many others: only one whose server had most of this time
            if (!wait_for_start(opening->id, until) && until == most)
            {
                std::scoped_lock lock(starts_mutex);
                auto found = starting.find(opening->id);

                if (found != starting.end() && found->second.began && Clock::now() - *found->second.began >= kStartWait * 3 / 4)
                {
                    slow_until[opening->line()] = Clock::now() + kSlowFor;
                }
            }
        }
    }
    // The shapes of a level in the name of its game. A server that ended with code or levels of this game builds no other one
    std::expected<std::shared_ptr<const ansekai::worlds::Built>, std::string> shapes_for(const std::string &game_id, const std::string &account, const std::string &hash,
                                                                                         const ansekai::worlds::Fetch &fetch = {})
    {
        if (ansekai::core::crashes::resting(game_id, account))
        {
            return std::unexpected(std::string(ansekai::core::crashes::kRests));
        }

        ansekai::core::crashes::Running running(game_id, account);

        return ansekai::worlds::shared(game_id, hash, fetch);
    }
} // namespace

/**
 * Open a room from a template
 */
std::expected<std::string, std::string> ansekai::rooms::open(Database &database, const std::string &game_id, const std::string &template_name, const Options &given)
{
    // The ids of the players as the database writes them, the room knows them by that
    Options options = given;

    std::ranges::transform(options.players, options.players.begin(), [](const std::string &player) { return ansekai::db::id(player); });

    auto rows = database.query("SELECT t.id, t.live_version, t.tick_rate, t.max_players, t.empty_close, t.lifetime, u.plan, t.mode, t.delivery, t.encryption, t.key_exchange, "
                               "v.world_hash, t.kick_suspicion, t.interest_radius, t.sync_objects::text, g.extra_limits::text FROM room_templates t JOIN games g ON g.id = t.game_id JOIN users u ON u.id = g.owner_id "
                               "LEFT JOIN room_template_versions v ON v.template_id = t.id AND v.version = t.live_version WHERE t.game_id = $1 AND t.name = $2",
                               {game_id, template_name});

    if (rows.empty())
    {
        return std::unexpected("template_not_found");
    }

    const auto &row = rows.front();

    if (!row[1])
    {
        return std::unexpected("template_not_published");
    }

    auto plan = ansekai::jams::lifted(ansekai::auth::plan_or_free(*row[6]), *row[15]);
    auto settings = ansekai::site::settings();
    auto regions = regions_of(database, game_id);
    std::string region = options.region.empty() ? regions.front() : options.region;

    // Only the regions the game picked, a room elsewhere would cost what the owner didn't choose
    if (std::ranges::find(regions, region) == regions.end())
    {
        return std::unexpected("region_not_allowed");
    }

    // Every region of a game that opens rooms everywhere has the rooms of the plan
    int max_rooms = plan.max_rooms * (extra_regions(database, game_id) ? static_cast<int>(regions.size()) : 1);

    // Asked here so nothing slow starts for a room that has no place, it takes its place below
    if (std::stoi(*database.query("SELECT count(*) FROM rooms WHERE game_id = $1 AND open", {game_id}).front()[0]) >= max_rooms)
    {
        return std::unexpected("too_many_rooms");
    }

    int64_t lifetime = options.lifetime_seconds.value_or(std::stoll(*row[5]));

    if (lifetime < 10 || lifetime > kMaxLifetimeSeconds)
    {
        return std::unexpected("invalid_lifetime");
    }

    for (const std::string &player : options.players)
    {
        if (!is_uuid(player) || database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player, game_id}).empty())
        {
            return std::unexpected("player_not_found");
        }
    }

    // The room runs here when the region is the one of this server, on a server of that region otherwise
    auto placed = place(database, regions, region, game_id);

    if (!placed)
    {
        return std::unexpected(placed.error());
    }

    std::string node = placed->first;
    region = placed->second;

    // Its server didn't answer the last start: the code hears it now and not the logs later
    if (node != settings->node_name && ansekai::rooms::network::is_quiet(node, game_id))
    {
        return std::unexpected("region_unavailable");
    }

    int version = std::stoi(*row[1]);
    auto bytecode = node == settings->node_name ? compiled(database, *row[0], version) : std::make_shared<const std::string>();

    if (!bytecode)
    {
        return std::unexpected("template_not_published");
    }

    // The world is made before the room exists, a room never starts without the level it was published with
    std::shared_ptr<const ansekai::worlds::Built> world_shapes;
    std::string world_hash = row[11] ? *row[11] : "";

    if (!world_hash.empty() && node == settings->node_name)
    {
        auto shapes = shapes_for(game_id, ansekai::players::account_of(database, game_id), world_hash);

        if (!shapes)
        {
            std::cerr << "the world of " << template_name << " didn't load: " << shapes.error() << std::endl;
            return std::unexpected("world_unavailable");
        }

        world_shapes = *shapes;
    }

    // A plan with a lower limit than the template ticks at its own limit
    int rate = std::min(std::stoi(*row[2]), plan.max_room_tick_rate);
    ansekai::rooms::Connection connection = {*row[7], *row[8], *row[9], *row[10]};
    std::string id = take_place(database, game_id, max_rooms);

    if (id.empty())
    {
        return std::unexpected("too_many_rooms");
    }

    auto opening = std::make_shared<Opening>();

    opening->place = std::make_unique<Place>(game_id, id);

    // Before the record: a player of a match sees the room the moment that is saved, and the room is there a little later
    opening->on_its_way = std::make_unique<OnItsWay>(id);

    {
        // The players of a match find their room at the same moment
        Transaction transaction(database);

        database.query("INSERT INTO rooms (id, game_id, template_id, template_name, version, node, region, tick_rate, closes_at) "
                       "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, now() + $9::int * interval '1 second')",
                       {id, game_id, *row[0], template_name, std::to_string(version), node, region, std::to_string(rate), std::to_string(lifetime)});

        for (const std::string &player : options.players)
        {
            database.query("INSERT INTO room_players (room_id, player_id) VALUES ($1, $2) ON CONFLICT DO NOTHING", {id, player});
        }

        transaction.commit();
    }

    auto access = ansekai::players::find_access_by_id(database, game_id, "plugins");

    if (!access)
    {
        close_record(database, id, "the game has no rooms anymore");

        return std::unexpected("template_not_found");
    }

    opening->id = id;
    opening->game_id = game_id;
    opening->template_name = template_name;

    // Code of the game opens it inside of its transaction, the others see the record of the room only when that is saved
    bool inside = database.transaction_depth > 0 && ansekai::realtime::holding();

    if (node != settings->node_name)
    {
        // The server of the room compiles the code itself, bytecode never comes from anywhere else
        std::string source = *database.query("SELECT source FROM room_template_versions WHERE template_id = $1 AND version = $2", {*row[0], std::to_string(version)}).front()[0];

        opening->node = node;
        opening->spec = {{"id", id},
                         {"game", game_id},
                         {"account", access->account},
                         {"template", template_name},
                         {"source", source},
                         {"region", region},
                         {"tickRate", rate},
                         {"budgetMs", plan.room_budget_ms},
                         {"maxPlayers", std::stoi(*row[3])},
                         {"emptyClose", row[4] ? json(std::stoll(*row[4])) : json(nullptr)},
                         {"lifetime", lifetime},
                         {"data", ansekai::core::parse_json(options.data)},
                         {"players", options.players},
                         {"connection",
                          {{"mode", connection.mode}, {"delivery", connection.delivery}, {"encryption", connection.encryption}, {"keyExchange", connection.key_exchange}}}};

        // The server of the room fetches the file of the world from here by its hash
        if (!world_hash.empty())
        {
            opening->spec["world"] = world_hash;
        }

        if (row[12])
        {
            opening->spec["kickSuspicion"] = std::stod(*row[12]);
        }

        if (row[13])
        {
            opening->spec["interestRadius"] = std::stod(*row[13]);
        }

        opening->spec["syncObjects"] = ansekai::core::parse_json(*row[14]);

        // A big world takes a while to fetch and build there
        opening->patience = world_hash.empty() ? std::chrono::seconds(10) : std::chrono::seconds(60);
    }
    else
    {
        auto room = std::make_shared<Room>();

        room->id = id;
        room->game_id = game_id;
        room->template_name = template_name;
        room->region = region;
        room->bytecode = std::move(bytecode);
        room->world_shapes = std::move(world_shapes);
        room->kick_suspicion = row[12] ? std::optional(std::stod(*row[12])) : std::nullopt;
        room->sync.set_interest(row[13] ? std::stof(*row[13]) : 0);
        room->sync.set_prefabs(ansekai::rooms::read_prefabs(ansekai::core::parse_json(*row[14])).value_or(std::map<std::string, ansekai::rooms::Prefab>{}));
        room->data = options.data;
        room->rate = rate;
        room->budget_ms = plan.room_budget_ms;
        room->max_players = std::stoi(*row[3]);
        room->connection = connection;
        room->access = *access;
        room->closes_at = Clock::now() + std::chrono::seconds(lifetime);
        room->allowed = {options.players.begin(), options.players.end()};

        if (row[4])
        {
            room->empty_close = std::chrono::seconds(std::stoll(*row[4]));
        }

        opening->room = std::move(room);
    }

    // A run that is undone leaves no room behind, and one that is saved finds a room that reads what the run wrote
    if (inside)
    {
        auto batch = t_batch.lock();

        if (!batch)
        {
            batch = std::make_shared<Batch>();
            batch->give_up = options.give_up;
            t_batch = batch;
            ansekai::realtime::after_commit([batch] { start_batch(*batch); });
            ansekai::realtime::after_told([batch] { wait_for_batch(*batch); });
        }

        batch->openings.push_back(std::move(opening));

        return id;
    }

    opening->on_its_way->begins();

    if (auto started = start_opening(*opening); !started && close_record(database, id, opening->room ? "the server stopped" : "the server of the region refused it"))
    {
        return std::unexpected(started.error());
    }

    start_is_over(*opening);

    return id;
}

/**
 * Start a room that a home sent here
 */
std::expected<void, std::string> ansekai::rooms::start_remote(const json &spec, const std::string &home)
{
    // A home opens rooms here for its own plans, this server keeps a share of itself: one home can't fill it, all of them can't take all of it
    if (host().remote(&home) >= kMaxRemoteRoomsOfHome || host().remote(nullptr) >= kMaxRemoteRooms)
    {
        return std::unexpected("server_full");
    }

    // Whose game it is, a home of before this doesn't say the account. Only for the record of deaths (core/crashes)
    std::string game_id = spec.value("game", std::string());
    std::string account = spec.contains("account") && spec["account"].is_string() && is_uuid(spec["account"].get<std::string>()) ? spec["account"].get<std::string>() : "";

    if (ansekai::core::crashes::resting(game_id, account))
    {
        return std::unexpected("template_not_published");
    }

    // By the hash of the source, every room of a template shares it
    ansekai::core::crashes::Running running(game_id, account);
    std::string source = spec.value("source", std::string());
    auto bytecode = ansekai::plugins::compiled("source " + ansekai::auth::sha256_hex(source), [&] { return std::optional(source); });

    if (!bytecode)
    {
        return std::unexpected("template_not_published");
    }

    const json &connection = spec.contains("connection") && spec["connection"].is_object() ? spec["connection"] : json::object();
    auto room = std::make_shared<Room>();

    room->id = spec.value("id", std::string());
    room->game_id = game_id;
    room->access.account = account;
    room->template_name = spec.value("template", std::string());
    room->region = spec.value("region", std::string());
    room->bytecode = std::move(bytecode);
    room->data = spec.contains("data") ? spec["data"].dump() : "null";
    room->rate = std::clamp(spec.value("tickRate", 1), 1, kTickRates.back());
    room->budget_ms = std::clamp(spec.value("budgetMs", kRemoteBudget), 100, kMostBudget);
    room->max_players = std::clamp(spec.value("maxPlayers", 16), 1, kMaxPlayers);
    room->connection = {connection.value("mode", std::string("websocket")), connection.value("delivery", std::string("reliable")),
                        connection.value("encryption", std::string("chacha20_poly1305")), connection.value("keyExchange", std::string("tls"))};
    room->closes_at = Clock::now() + std::chrono::seconds(std::clamp<int64_t>(spec.value("lifetime", kDefaultLifetimeSeconds), 10, kMaxLifetimeSeconds));
    room->remote_room = true;
    room->home = home;

    if (spec.contains("kickSuspicion") && spec["kickSuspicion"].is_number() && spec["kickSuspicion"].get<double>() > 0 && spec["kickSuspicion"].get<double>() < 1)
    {
        room->kick_suspicion = spec["kickSuspicion"].get<double>();
    }

    if (spec.contains("interestRadius") && spec["interestRadius"].is_number() && spec["interestRadius"].get<double>() >= 1 && spec["interestRadius"].get<double>() <= 10000)
    {
        room->sync.set_interest(spec["interestRadius"].get<float>());
    }

    if (spec.contains("syncObjects"))
    {
        room->sync.set_prefabs(ansekai::rooms::read_prefabs(spec["syncObjects"]).value_or(std::map<std::string, ansekai::rooms::Prefab>{}));
    }

    if (!is_uuid(room->id) || !is_uuid(room->game_id) || host().find(room->id))
    {
        return std::unexpected("invalid_request");
    }

    // The world comes from the home in pieces and stays only in memory, the shapes of the server keep it while its rooms run
    if (std::string world = spec.value("world", std::string()); !world.empty())
    {
        if (world.size() != 64 || !std::ranges::all_of(world, [](char letter) { return std::isxdigit(static_cast<unsigned char>(letter)) != 0; }))
        {
            return std::unexpected("invalid_request");
        }

        auto shapes = shapes_for(room->game_id, room->access.account, world, [&] { return ansekai::rooms::network::fetch_world(home, room->game_id, world); });

        if (!shapes)
        {
            std::cerr << "the world of a room of " << home << " didn't load: " << shapes.error() << std::endl;
            return std::unexpected("world_unavailable");
        }

        room->world_shapes = *shapes;
    }

    // Only what the code needs to know about its game, every call to its data goes to the home
    room->access.game_id = room->game_id;
    room->access.module = "plugins";
    room->access.mode = room->connection.mode;
    room->access.delivery = room->connection.delivery;
    room->access.encryption = room->connection.encryption;
    room->access.key_exchange = room->connection.key_exchange;

    if (spec.contains("emptyClose") && spec["emptyClose"].is_number_integer())
    {
        room->empty_close = std::chrono::seconds(spec["emptyClose"].get<int64_t>());
    }

    for (const json &player : spec.value("players", json::array()))
    {
        if (player.is_string())
        {
            room->allowed.insert(player.get<std::string>());
        }
    }

    if (!host().start(std::move(room)))
    {
        return std::unexpected("region_updating");
    }

    return {};
}

/**
 * Close a room here for its home
 */
void ansekai::rooms::close_here(const std::string &room_id, const std::string &reason)
{
    if (auto room = host().find(room_id))
    {
        close(room->game_id, room_id, reason);
    }
}

/**
 * Does a room here run for that home
 */
bool ansekai::rooms::homed_by(const std::string &room_id, const std::string &home)
{
    auto room = host().find(room_id);

    return room && room->remote_room && room->home == home;
}

/**
 * What the rooms here tell their homes
 */
std::map<std::string, json> ansekai::rooms::collect_beats(const std::set<std::string> &busy)
{
    std::map<std::string, json> beats;

    for (const auto &room : host().all())
    {
        if (!room->remote_room || room->finished || busy.contains(room->home))
        {
            continue;
        }

        meter_room(*room);
        tell_waits(*room);

        json entry = {{"id", room->id},
                      {"players", room->room_players().size()},
                      {"logs", json::array()}};

        tell_use(*room, entry);

        {
            std::scoped_lock lock(room->mutex);

            for (auto &line : std::exchange(room->beat_logs, {}))
            {
                entry["logs"].push_back({{"failed", line.failed}, {"message", std::move(line.message)}});
            }

            entry["cheats"] = json::array();

            for (auto &line : std::exchange(room->beat_cheats, {}))
            {
                entry["cheats"].push_back({{"failed", line.failed}, {"message", std::move(line.message)}});
            }
        }

        beats[room->home]["rooms"].push_back(std::move(entry));
    }

    std::scoped_lock lock(ends_mutex);

    std::erase_if(ends, [&beats, &busy](auto &entry)
    {
        auto &[home, list] = entry;

        if (busy.contains(home))
        {
            return false;
        }

        for (auto &end : list)
        {
            beats[home]["ended"].push_back(std::move(end));
        }

        return true;
    });

    return beats;
}

/**
 * Keep what a beat that didn't arrive carried
 */
void ansekai::rooms::return_beat(const std::string &home, const json &beat)
{
    // Use of open rooms goes back on them, the logs of a lost beat are a help and can go
    std::vector<json> over;

    for (const json &entry : beat.value("rooms", json::array()))
    {
        if (auto room = host().find(entry.value("id", std::string())))
        {
            keep_use(*room, entry["usage"]);
        }
        else
        {
            over.push_back(entry);
        }
    }

    std::scoped_lock lock(ends_mutex);

    // A room that ended meanwhile says it with its end, what it used in all is in there already
    for (const json &entry : over)
    {
        for (json &end : ends[home])
        {
            if (end["id"] != entry["id"])
            {
                continue;
            }

            for (const auto &[name, value] : entry["usage"].items())
            {
                end["usage"][name] = end["usage"].value(name, int64_t(0)) + value.get<int64_t>();
            }
        }
    }

    for (const json &end : beat.value("ended", json::array()))
    {
        ends[home].push_back(end);
    }
}

namespace
{
    // Is it worth to wait for a room: only for an id that is on its way, a guess hears at once that there is no such room, and so does the run that opened the
    // room: it starts when that run is over. Another run that heard of the room before its record is saved doesn't wait either, it may hold rows the first one
    // needs until then
    bool is_on_its_way(const std::string &room_id, const std::string &game_id)
    {
        return !wait_for_start(room_id, Clock::now()) && !opening_here(room_id, game_id) &&
               !ansekai::db::thread_connection().query("SELECT 1 FROM rooms WHERE id = $1 AND game_id = $2 AND open", {ansekai::db::id(room_id), ansekai::db::id(game_id)}).empty();
    }
} // namespace

/**
 * Let a player into a room
 */
bool ansekai::rooms::add_player(Database &database, const std::string &game_id, const std::string &room_id, const std::string &player_id)
{
    // The same code opened it a moment ago, the room starts with the player among those it knows
    if (auto opening = opening_here(room_id, game_id))
    {
        if (opening->closed)
        {
            return false;
        }

        database.query("INSERT INTO room_players (room_id, player_id) VALUES ($1, $2) ON CONFLICT (room_id, player_id) DO UPDATE SET added_at = now()", {room_id, player_id});

        if (opening->room && !opening->room->allowed.empty())
        {
            opening->room->allowed.insert(player_id);
        }
        else if (!opening->room && !opening->spec["players"].empty())
        {
            opening->spec["players"].push_back(player_id);
        }

        return true;
    }

    // Code holds what it wrote meanwhile, so not longer than for a start
    auto room = host().find(room_id);

    if (!room && is_on_its_way(room_id, game_id))
    {
        wait_for_room(room_id, kStartWait);
        room = host().find(room_id);
    }
    else if (!room)
    {
        // Its start may have ended between the two looks
        room = host().find(room_id);
    }

    // A room of a game here that runs on another server: the record is here, the list of who may join is there
    if (!room)
    {
        auto rows = database.query("SELECT node FROM rooms WHERE id = $1 AND game_id = $2 AND open", {room_id, game_id});

        // Code adds many players one after the other: a server that doesn't answer isn't asked for each of them
        if (rows.empty() || !Unanswered::may_ask(*rows.front()[0], game_id))
        {
            return false;
        }

        auto added = ansekai::rooms::network::call(*rows.front()[0], "/api/network/rooms/add", {{"room", room_id}, {"game", game_id}, {"player", player_id}}, kAskWait);

        Unanswered::asked(*rows.front()[0], game_id, added || added.error().status != 0);

        if (!added)
        {
            return false;
        }

        database.query("INSERT INTO room_players (room_id, player_id) VALUES ($1, $2) ON CONFLICT (room_id, player_id) DO UPDATE SET added_at = now()", {room_id, player_id});

        return true;
    }

    if (room->game_id != game_id || room->finished)
    {
        return false;
    }

    if (!room->remote_room)
    {
        database.query("INSERT INTO room_players (room_id, player_id) VALUES ($1, $2) ON CONFLICT (room_id, player_id) DO UPDATE SET added_at = now()", {room_id, player_id});
    }

    std::scoped_lock lock(room->mutex);

    // A room that was open to everyone stays so, the player only learns where to go
    if (!room->allowed.empty())
    {
        room->allowed.insert(player_id);
    }

    return true;
}

/**
 * End a room
 */
bool ansekai::rooms::close(const std::string &game_id, const std::string &room_id, const std::string &reason, const std::string &result)
{
    if (auto opening = opening_here(room_id, game_id))
    {
        if (!opening->closed)
        {
            opening->closed = true;
            close_record(ansekai::db::thread_connection(), room_id, reason, result);
        }

        return true;
    }

    auto room = host().find(room_id);

    if (!room)
    {
        // A room on another server hears it now, or with its next beat when the call doesn't arrive
        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("UPDATE rooms SET close_request = $3 WHERE id = $1 AND game_id = $2 AND open AND node <> $4 RETURNING node",
                                   {room_id, game_id, reason, ansekai::site::settings()->node_name});

        // One whose start isn't over is asked for nothing yet: nobody waits for it here, a game that stops may have many. Its first beat carries the request
        if (!rows.empty())
        {
            if (wait_for_start(room_id, Clock::now()))
            {
                auto ask = [node = *rows.front()[0], game_id, room_id, reason] { ask_to_close(node, game_id, room_id, reason); };

                // Only once the run of code is saved, one that is undone closed nothing
                if (database.transaction_depth > 0 && ansekai::realtime::holding())
                {
                    ansekai::realtime::after_told(ask);
                }
                else
                {
                    ask();
                }
            }

            return true;
        }

        // The same for one that is about to run here, the end of its start closes it
        if (!wait_for_start(room_id, Clock::now()) && !database.query("SELECT 1 FROM rooms WHERE id = $1 AND game_id = $2 AND open", {room_id, game_id}).empty())
        {
            std::scoped_lock lock(starts_mutex);

            if (auto found = starting.find(room_id); found != starting.end())
            {
                found->second.close = found->second.close.value_or(std::pair(reason, result));
                return true;
            }
        }

        // Its start ended between the two looks
        room = host().find(room_id);

        if (!room)
        {
            return false;
        }
    }

    if (room->game_id != game_id)
    {
        return false;
    }

    std::scoped_lock lock(room->mutex);

    if (room->closing)
    {
        return true;
    }

    room->closing = true;
    room->close_reason = reason;
    room->close_result = result;

    return true;
}

/**
 * The open rooms of a game
 */
std::vector<ansekai::rooms::Summary> ansekai::rooms::open_rooms(const std::string &game_id)
{
    std::vector<Summary> rooms;

    // Rooms of this server count their players now, the others as their last beat said
    for (const auto &row : ansekai::db::thread_connection().query("SELECT id, template_name, players, region, node FROM rooms WHERE game_id = $1 AND open ORDER BY created_at", {game_id}))
    {
        auto room = host().find(*row[0]);

        rooms.push_back({*row[0], *row[1], room ? static_cast<int>(room->room_players().size()) : std::stoi(*row[2]), *row[3], *row[4]});
    }

    return rooms;
}

/**
 * Bytes of the players of the rooms here since the last call
 */
ansekai::rooms::Bytes ansekai::rooms::take_bytes()
{
    Bytes taken;

    for (const auto &room : host().all())
    {
        int64_t sent = room->sent_bytes.exchange(0);
        int64_t received = room->received_bytes.exchange(0);

        taken.sent += sent;
        taken.received += received;

        // A room of a game of another server tells its home with the beat
        if (!room->remote_room)
        {
            taken.games[room->game_id].sent += sent;
            taken.games[room->game_id].received += received;
        }
    }

    return taken;
}

/**
 * The rooms of this server by game
 */
std::map<std::string, ansekai::rooms::Count> ansekai::rooms::counts_here()
{
    return host().counts();
}

/**
 * End every room of a game
 */
void ansekai::rooms::stop_game(const std::string &game_id)
{
    for (const auto &room : open_rooms(game_id))
    {
        close(game_id, room.id, "the game is stopped");
    }
}

/**
 * Close the records of rooms that this server had when it stopped
 */
void ansekai::rooms::forget_lost(Database &database)
{
    database.query("UPDATE rooms SET open = false, closed_at = now(), close_reason = 'the server stopped', players = 0 WHERE open AND node = $1",
                   {ansekai::site::settings()->node_name});
}

/**
 * The rooms that run here
 */
int64_t ansekai::rooms::running()
{
    return static_cast<int64_t>(host().all().size());
}

/**
 * End every room before the server stops
 */
void ansekai::rooms::stop_all(std::chrono::milliseconds at_most)
{
    auto rooms = host().stop();

    for (const auto &room : rooms)
    {
        std::scoped_lock lock(room->mutex);

        if (!room->closing)
        {
            room->closing = true;
            room->close_reason = "the server stopped";
        }
    }

    // The rooms end on their own threads like any close, stop runs there with its usual budget
    auto until = Clock::now() + at_most;

    while (!host().all().empty() && Clock::now() < until)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    if (!rooms.empty())
    {
        std::cerr << "rooms ended for the stop: " << rooms.size() - host().all().size() << " of " << rooms.size() << std::endl;
    }
}

/**
 * Let a player in or out of a room, the join gives the ticket of the socket
 */
std::expected<ansekai::rooms::Entry, std::string> ansekai::rooms::join(const std::string &game_id, const std::string &room_id, const std::string &player_id)
{
    // A client that hears of a room the moment its record is saved may be here before the room is there
    auto room = host().find(room_id);

    if (!room && is_on_its_way(room_id, game_id))
    {
        // A room of this server is there at once. One that takes longer is waited for by a few, the SDKs of the others ask again
        if (!wait_for_start(room_id, Clock::now() + kShortWait))
        {
            Seat seat(game_id);

            if (!seat)
            {
                return std::unexpected("busy");
            }

            wait_for_room(room_id, kLineWait);
        }

        room = host().find(room_id);
    }
    else if (!room)
    {
        // Its start may have ended between the two looks
        room = host().find(room_id);
    }

    // The server of the room checks the player and gives the ticket, the client goes there with it
    if (!room)
    {
        auto rows = ansekai::db::thread_connection().query("SELECT node FROM rooms WHERE id = $1 AND game_id = $2 AND open", {room_id, game_id});

        if (rows.empty() || *rows.front()[0] == ansekai::site::settings()->node_name)
        {
            return std::unexpected("room_not_found");
        }

        auto answer = ansekai::rooms::network::call(*rows.front()[0], "/api/network/rooms/join", {{"room", room_id}, {"game", game_id}, {"player", player_id}});

        if (!answer)
        {
            const json &body = answer.error().body;

            return std::unexpected(body.is_object() && body.contains("error") && body["error"].is_string() ? body["error"].get<std::string>() : "room_unavailable");
        }

        return Entry{answer->value("ticket", std::string()), ansekai::rooms::network::address(*rows.front()[0]), answer->value("webtransport", json(nullptr))};
    }

    if (room->game_id != game_id || room->finished)
    {
        return std::unexpected("room_not_found");
    }

    {
        std::scoped_lock lock(room->mutex);

        if (room->closing)
        {
            return std::unexpected("room_not_found");
        }

        if (!room->allowed.empty() && !room->allowed.contains(player_id))
        {
            return std::unexpected("not_invited");
        }

        if (static_cast<int>(room->connected.size()) >= room->max_players && !room->connected.contains(player_id))
        {
            return std::unexpected("room_full");
        }

        if (auto kicked = room->kicked.find(player_id); kicked != room->kicked.end())
        {
            if (Clock::now() - kicked->second < kKickedFor)
            {
                return std::unexpected("kicked");
            }

            room->kicked.erase(kicked);

            std::scoped_lock quick(room->inbox_mutex);

            room->out.erase(player_id);
        }
    }

    return Entry{host().give_ticket(room_id, player_id), "", ansekai::webtransport::info()};
}

/**
 * Describe an open room for a client
 */
std::optional<std::string> ansekai::rooms::describe(const std::string &game_id, const std::string &room_id)
{
    auto rows = ansekai::db::thread_connection().query("SELECT r.template_name, r.region, r.tick_rate, r.players, t.max_players, EXTRACT(EPOCH FROM r.closes_at - now())::bigint, "
                                                       "t.mode, t.delivery, t.encryption, t.key_exchange, r.node FROM rooms r LEFT JOIN room_templates t ON t.id = r.template_id "
                                                       "WHERE r.id = $1 AND r.game_id = $2 AND r.open",
                                                       {room_id, game_id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    const auto &row = rows.front();
    auto room = host().find(room_id);
    auto text = [&row](std::size_t index, const char *fallback) { return row[index] ? *row[index] : std::string(fallback); };
    std::string node = *row[10];

    return json{{"id", room_id},
                {"template", *row[0]},
                {"region", *row[1]},
                {"tickRate", std::stoi(*row[2])},
                {"players", room ? static_cast<int>(room->room_players().size()) : std::stoi(*row[3])},
                {"maxPlayers", room ? room->max_players : std::stoi(text(4, "16"))},
                {"closesIn", std::max<int64_t>(std::stoll(*row[5]), 0)},
                {"url", node == ansekai::site::settings()->node_name ? "" : ansekai::rooms::network::address(node)},
                {"connection", {{"mode", text(6, "websocket")}, {"delivery", text(7, "reliable")}, {"encryption", text(8, "chacha20_poly1305")}, {"keyExchange", text(9, "tls")}}}}
        .dump();
}

/**
 * Answer the upgrade of a socket of a room
 */
Response ansekai::rooms::socket_accept(const Request &request, std::string &socket_game)
{
    auto ticket = host().take_ticket(request.query_value("ticket"));

    if (!ticket)
    {
        return error_response(401, "invalid_ticket");
    }

    auto room = host().find(ticket->room);

    if (!room || room->finished)
    {
        return error_response(404, "room_not_found");
    }

    socket_game = socket_key(ticket->room, ticket->player);

    return {.status = 0};
}

namespace
{
    // Text of a player's message, a value of another type is no text: json::value would throw and the throw would end the server
    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // A message of a player that throws loses only its answer, the throw would end the thread of its connection or the whole server
    template <typename Run> std::string guarded(const std::string &socket_game, std::size_t size, Run run)
    {
        std::string reply;

        try
        {
            reply = run();
        }
        catch (const std::exception &error)
        {
            std::cerr << "a message of a player in " << socket_game << " failed: " << error.what() << std::endl;
        }

        // What came from the player and the answer that goes back to it
        if (auto target = socket_target(socket_game))
        {
            if (auto room = host().find(target->first))
            {
                room->count_bytes(static_cast<int64_t>(reply.size()), static_cast<int64_t>(size));
            }
        }

        return reply;
    }

    // What a player says to its room, the same on every connection: hello, message or leave
    // The body of a move: object, epoch and seq as varints, the time of the room as an f64, then position, rotation and velocity as f32
    bool read_move(ansekai::wire::Reader &reader, ansekai::rooms::Move &move)
    {
        uint64_t object = 0;
        uint64_t epoch = 0;

        if (!reader.varint(object) || !reader.varint(epoch) || !reader.varint(move.seq) || !reader.f64(move.time) || object > UINT32_MAX || epoch > UINT32_MAX ||
            !std::isfinite(move.time))
        {
            return false;
        }

        move.object = static_cast<uint32_t>(object);
        move.epoch = static_cast<uint32_t>(epoch);

        for (float *value : {&move.position[0], &move.position[1], &move.position[2], &move.rotation[0], &move.rotation[1], &move.rotation[2], &move.rotation[3],
                             &move.velocity[0], &move.velocity[1], &move.velocity[2]})
        {
            if (!reader.f32(*value) || !std::isfinite(*value) || std::fabs(*value) > 1.0e5f)
            {
                return false;
            }
        }

        return true;
    }

    // A move that came the slow way, a link or a socket that isn't the quick one
    void take_move(const std::string &socket_game, ansekai::rooms::Move move)
    {
        auto target = socket_target(socket_game);
        auto room = target ? host().find(target->first) : nullptr;

        if (!room || room->finished)
        {
            return;
        }

        std::scoped_lock lock(room->mutex);

        if (room->connected.contains(target->second) && !room->kicked.contains(target->second))
        {
            move.came = wall_seconds();
            room->sync.move(target->second, move);
        }
    }

    json answer(const std::string &socket_game, const std::shared_ptr<Channel> &channel, const std::string &type, const json *data, bool binary, bool datagrams = false)
    {
        auto status = [](int code, json body) { return json{{"status", code}, {"body", std::move(body)}}; };
        auto target = socket_target(socket_game);
        auto room = target ? host().find(target->first) : nullptr;

        if (!room || room->finished)
        {
            return status(404, {{"error", "room_not_found"}});
        }

        const std::string &player = target->second;
        std::scoped_lock lock(room->mutex);

        if (room->kicked.contains(player))
        {
            return status(403, {{"error", "kicked"}});
        }

        // The first thing a socket says, from then on the room can reach it
        if (type == "hello")
        {
            // Tickets are given while there is room, many of them at once could fill more than there is
            if (!room->connected.contains(player) && static_cast<int>(room->connected.size()) >= room->max_players)
            {
                return status(409, {{"error", "room_full"}});
            }

            auto [entry, added] = room->connected.insert_or_assign(player, channel);

            room->greet(player, true);

            // A new socket starts the state over, it gets the whole state with the next change
            room->seats[player] = {.binary = binary, .acked = 0, .viewer = {}};
            room->heard.erase(player); // Its first pong starts the watch again
            room->seats[player].viewer.reliable = !datagrams; // Datagrams may get lost, its state counts as had when it acks

            if (added)
            {
                room->tell("join", player);
            }

            room->sync_greet.insert(player);

            json players = json::array();

            for (const auto &[name, link] : room->connected)
            {
                players.push_back(name);
            }

            return status(200, {{"room", room->id}, {"players", players}});
        }

        if (!room->connected.contains(player))
        {
            return status(409, {{"error", "say_hello_first"}});
        }

        if (type == "ack")
        {
            if (data && data->is_object() && data->contains("seq") && (*data)["seq"].is_number_unsigned())
            {
                auto &seat = room->seats[player];

                seat.acked = std::max(seat.acked, static_cast<uint32_t>(std::min<uint64_t>((*data)["seq"].get<uint64_t>(), UINT32_MAX)));
            }

            return status(200, json::object());
        }

        if (type == "pong")
        {
            if (data && data->is_object() && data->contains("time") && (*data)["time"].is_number())
            {
                room->take_pong(player, (*data)["time"].get<double>(), wall_seconds());
            }

            return status(200, json::object());
        }

        if (type == "message")
        {
            std::string text = data ? data->dump() : "null";

            if (!data || !ansekai::data::storable(*data) || text.size() > ansekai::data::kMaxValueSize)
            {
                return status(400, {{"error", "invalid_message"}});
            }

            // A flood waits for nothing, the room can only run so much
            if (!room->takes_message(player, text.size()))
            {
                return status(429, {{"error", "room_busy"}});
            }

            room->add_message(player, text);

            return status(202, json::object());
        }

        if (type == "leave")
        {
            // One that was held up comes from a connection the player left already, it is in the room with another one since
            auto here = room->connected.find(player);

            if (here == room->connected.end() || here->second.expired() || here->second.lock() == channel)
            {
                room->gone(player);
            }

            return status(200, json::object());
        }

        // Synced objects move in the binary format only, their moves and snapshots are packets of their own
        if (type == "sync.spawn")
        {
            if (!room->seats[player].binary)
            {
                return status(400, {{"error", "sync_needs_binary"}});
            }

            auto spawned = room->sync.spawn(player, data ? *data : json(nullptr), wall_seconds());

            return spawned ? status(200, {{"object", *spawned}}) : status(400, {{"error", spawned.error()}});
        }

        // Every object there is, for a client that saw one in a snapshot it was never told of: an event of UDP may get lost, a call is asked again
        if (type == "sync.list")
        {
            json objects = json::array();

            for (json &object : room->sync.everything(player))
            {
                objects.push_back(std::move(object));
            }

            return status(200, {{"objects", objects}});
        }

        if (type == "sync.despawn")
        {
            // The binary format gives a number as a signed integer
            bool gone = data && data->is_object() && data->contains("object") && (*data)["object"].is_number_integer() && (*data)["object"].get<int64_t>() >= 0 &&
                        room->sync.despawn(player, static_cast<uint32_t>(std::min<int64_t>((*data)["object"].get<int64_t>(), UINT32_MAX)), wall_seconds());

            return gone ? status(200, json::object()) : status(404, {{"error", "object_not_found"}});
        }

        return status(404, {{"error", "unknown_type"}});
    }

    // A packet of the binary format: a call gets a reply, an input, an ack and a pong get nothing
    std::string binary_answer(const std::string &socket_game, const std::shared_ptr<Channel> &channel, std::string_view message, bool datagrams = false)
    {
        using namespace ansekai::plugins::replica;

        ansekai::wire::Reader reader(message);
        uint8_t kind = 0;

        if (!reader.byte(kind))
        {
            return "";
        }

        if (kind == kCall)
        {
            uint64_t id = 0;
            std::string type;
            json data;

            if (!reader.varint(id) || !reader.text(type) || !reader.json(data))
            {
                return "";
            }

            json reply = answer(socket_game, channel, type, data.is_null() ? nullptr : &data, true, datagrams);
            ansekai::wire::Writer writer;

            writer.byte(kReply);
            writer.varint(id);
            writer.varint(reply["status"].get<uint64_t>());
            writer.json(reply["body"]);

            return writer.take();
        }

        json data;

        if (kind == kInput && reader.json(data))
        {
            answer(socket_game, channel, "message", &data, true);
        }
        else if (ansekai::rooms::Move move; kind == kMove && read_move(reader, move))
        {
            take_move(socket_game, move);
        }
        else if (uint64_t seq = 0; kind == kAck && reader.varint(seq))
        {
            data = {{"seq", seq}};
            answer(socket_game, channel, "ack", &data, true);
        }
        else if (double time = 0; kind == kPong && reader.f64(time))
        {
            data = {{"time", time}};
            answer(socket_game, channel, "pong", &data, true);
        }

        return "";
    }
} // namespace

/**
 * Run a message of a WebSocket of a room
 */
std::string ansekai::rooms::socket_message(const std::string &socket_game, const std::shared_ptr<Channel> &channel, std::string_view message, bool binary)
{
    return guarded(socket_game, message.size(), [&]
    {
        if (binary)
        {
            return binary_answer(socket_game, channel, message);
        }

        json body = ansekai::core::parse_json(message);
        json id = body.is_object() ? body.value("id", json(nullptr)) : json(nullptr);
        std::string type = body.is_object() ? text_field(body, "type") : "";
        auto data = body.is_object() ? body.find("data") : body.end();

        return json{{"id", id}, {"reply", answer(socket_game, channel, type, body.is_object() && data != body.end() ? &*data : nullptr, false)}}.dump();
    });
}

/**
 * Open the socket of a room on the network thread
 */
std::optional<Response> ansekai::rooms::socket_accept_quick(const Request &request, std::string &socket_game)
{
    if (request.query_value("ticket").empty())
    {
        return std::nullopt;
    }

    return socket_accept(request, socket_game);
}

/**
 * Take an input, an ack or a pong on the network thread
 */
std::optional<std::string> ansekai::rooms::socket_quick(const std::string &socket_game, std::string_view message, bool binary)
{
    using namespace ansekai::plugins::replica;

    auto target = socket_target(socket_game);

    if (!target)
    {
        return std::nullopt;
    }

    Note note{.player = target->second};
    std::optional<json> id; // A note in text has an id, its answer comes at once

    if (binary)
    {
        ansekai::wire::Reader reader(message);
        uint8_t kind = 0;
        json data;

        if (!reader.byte(kind))
        {
            return std::nullopt;
        }

        if (kind == kInput && reader.json(data))
        {
            note.type = "message";
            note.message = data.dump();
        }
        else if (kind == kMove && read_move(reader, note.move))
        {
            note.type = "move";
            note.move.came = wall_seconds();
        }
        else if (kind == kAck && reader.varint(note.seq))
        {
            note.type = "ack";
        }
        else if (kind == kPong && reader.f64(note.time))
        {
            note.type = "pong";
            note.came = wall_seconds();
        }
        else
        {
            return std::nullopt;
        }
    }
    else
    {
        json body = ansekai::core::parse_json(message);
        std::string type = body.is_object() ? text_field(body, "type") : "";
        auto data = body.is_object() ? body.find("data") : body.end();

        if (type != "message" && type != "ack" && type != "pong")
        {
            return std::nullopt;
        }

        id = body.value("id", json(nullptr));
        note.type = type;

        if (type == "message")
        {
            if (data == body.end())
            {
                return json{{"id", *id}, {"reply", {{"status", 400}, {"body", {{"error", "invalid_message"}}}}}}.dump();
            }

            note.message = data->dump();
        }
        else if (type == "ack" && data != body.end() && data->is_object() && data->contains("seq") && (*data)["seq"].is_number_unsigned())
        {
            note.seq = (*data)["seq"].get<uint64_t>();
        }
        else if (type == "pong" && data != body.end() && data->is_object() && data->contains("time") && (*data)["time"].is_number())
        {
            note.time = (*data)["time"].get<double>();
            note.came = wall_seconds();
        }
        else if (type != "message")
        {
            return std::nullopt;
        }
    }

    // The checks of the pool run here too, only what is wrong with the message itself gets an answer at once
    if (note.type == "message")
    {
        json value = ansekai::core::parse_json(note.message);

        if (value.is_discarded() || !ansekai::data::storable(value) || note.message.size() > ansekai::data::kMaxValueSize)
        {
            return id ? json{{"id", *id}, {"reply", {{"status", 400}, {"body", {{"error", "invalid_message"}}}}}}.dump() : "";
        }
    }

    auto room = host().find(target->first);

    if (!room || room->finished)
    {
        return id ? json{{"id", *id}, {"reply", {{"status", 404}, {"body", {{"error", "room_not_found"}}}}}}.dump() : "";
    }

    int status = note.type == "message" ? 202 : 200;

    {
        std::scoped_lock lock(room->inbox_mutex);

        // A player that didn't say hello or was kicked hears why from the pool
        if (!room->greeted.contains(note.player))
        {
            return std::nullopt;
        }

        // More than a room takes at once only waits to be dropped, and a player that floods loses its own moves and pongs and no one else's
        auto &waits = room->inbox_of[note.player];

        if (waits.notes >= kNotesOfPlayer || waits.bytes + note.message.size() > kInboxOfPlayer || room->inbox.size() >= kMaxNotes)
        {
            return id ? json{{"id", *id}, {"reply", {{"status", 429}, {"body", {{"error", "room_busy"}}}}}}.dump() : "";
        }

        waits.notes++;
        waits.bytes += note.message.size();
        room->inbox.push_back(std::move(note));
    }

    room->count_bytes(0, static_cast<int64_t>(message.size()));

    if (!id)
    {
        return "";
    }

    return json{{"id", *id}, {"reply", {{"status", status}, {"body", json::object()}}}}.dump();
}

/**
 * Answer busy to a message that found no room
 */
std::string ansekai::rooms::socket_refusal(std::string_view message, bool binary)
{
    const json busy = {{"error", "busy"}};

    if (binary)
    {
        ansekai::wire::Reader reader(message);
        uint8_t kind = 0;
        uint64_t id = 0;

        if (!reader.byte(kind) || kind != ansekai::plugins::replica::kCall || !reader.varint(id))
        {
            return "";
        }

        ansekai::wire::Writer writer;

        writer.byte(ansekai::plugins::replica::kReply);
        writer.varint(id);
        writer.varint(503);
        writer.json(busy);

        return writer.take();
    }

    json body = ansekai::core::parse_json(message);

    if (!body.is_object() || !body.contains("id"))
    {
        return "";
    }

    return json{{"id", body["id"]}, {"reply", {{"status", 503}, {"body", busy}}}}.dump();
}

/**
 * Run a packet of a WebTransport session of a room, its state goes in datagrams
 */
std::string ansekai::rooms::session_message(const std::string &socket_game, const std::shared_ptr<Channel> &channel, std::string_view message)
{
    return guarded(socket_game, message.size(), [&] { return binary_answer(socket_game, channel, message, true); });
}

/**
 * Run a message of a TCP or UDP client of a room, it calls like the modules do: the type is the method and the data is in the params
 */
std::string ansekai::rooms::link_message(const std::string &socket_game, const std::shared_ptr<Channel> &channel, std::string_view message)
{
    return guarded(socket_game, message.size(), [&]
    {
        // JSON starts with a brace, the binary format with a byte from 0x80
        if (!message.empty() && static_cast<uint8_t>(message.front()) >= 0x80)
        {
            return binary_answer(socket_game, channel, message);
        }

        json body = ansekai::core::parse_json(message);
        std::string type = body.is_object() ? text_field(body, "method") : "";
        auto params = body.is_object() ? body.find("params") : body.end();
        bool given = body.is_object() && params != body.end() && params->is_object() && params->contains("data");

        return answer(socket_game, channel, type, given ? &(*params)["data"] : nullptr, false).dump();
    });
}

/**
 * How a message of a link stands in line
 */
ansekai::link::Turn ansekai::rooms::link_turn(std::string_view message)
{
    using namespace ansekai::plugins::replica;
    using ansekai::link::Turn;

    uint8_t kind = message.empty() ? 0 : static_cast<uint8_t>(message.front());

    if (kind == kMove || kind == kAck || kind == kPong)
    {
        return Turn::Passes;
    }

    // In JSON an input looks like a call of the same name, so it waits like one. Every client writes the method first, one that doesn't waits its time too
    std::string_view start = message.substr(0, 32);
    bool note = start.starts_with('{') && (start.contains("\"pong\"") || start.contains("\"ack\""));

    return kind == kInput || note ? Turn::Follows : Turn::Ordered;
}

/**
 * Take a move, an ack or a pong of a link on its thread
 */
std::optional<std::string> ansekai::rooms::link_quick(const std::string &socket_game, std::string_view message)
{
    using namespace ansekai::plugins::replica;

    uint8_t kind = message.empty() ? 0 : static_cast<uint8_t>(message.front());

    // An input takes longer to read and has to stay in line with the calls, it runs like them
    if (kind != kMove && kind != kAck && kind != kPong)
    {
        return std::nullopt;
    }

    // One thread serves every link, a message that throws loses only itself
    try
    {
        return socket_quick(socket_game, message, true);
    }
    catch (const std::exception &error)
    {
        std::cerr << "a message of a player in " << socket_game << " failed: " << error.what() << std::endl;
        return "";
    }
}

/**
 * The answer of a message of a link that finds no room
 */
std::string ansekai::rooms::link_refusal(std::string_view message)
{
    bool binary = !message.empty() && static_cast<uint8_t>(message.front()) >= 0x80;

    return binary ? socket_refusal(message, true) : json{{"status", 503}, {"body", {{"error", "busy"}}}}.dump();
}

/**
 * The game a socket counts for
 */
std::string ansekai::rooms::game_of_socket(const std::string &socket_game)
{
    auto target = socket_target(socket_game);

    if (!target)
    {
        return socket_game;
    }

    auto room = host().find(target->first);

    return room ? room->game_id : target->first;
}

/**
 * Should a socket of a room close now
 */
bool ansekai::rooms::socket_closed(const std::string &socket_game)
{
    auto target = socket_target(socket_game);
    auto room = target ? host().find(target->first) : nullptr;

    if (!room || room->finished)
    {
        return true;
    }

    // The network threads ask this for every socket, the lock of the room is held for whole steps
    std::scoped_lock lock(room->inbox_mutex);

    return room->out.contains(target->second);
}

/**
 * Count the memory that open rooms held since the last time
 */
void ansekai::rooms::meter_memory()
{
    for (const auto &room : host().all())
    {
        meter_room(*room);
    }
}

/**
 * Write the waiting log lines
 */
void ansekai::rooms::flush_logs(Database &database)
{
    run_drops();

    auto lines = host().take_logs();

    if (!lines.empty())
    {
        ansekai::logs::write(database, "room", lines);
    }

    if (auto cheats = host().take_cheats(); !cheats.empty())
    {
        ansekai::logs::write(database, "cheat", cheats);
    }
}

/**
 * Hand out a key of TCP or UDP for a ticket of a room
 */
Response ansekai::rooms::open_link(const core::Config &config, const Request &request)
{
    // Checked before the ticket is used, a client that missed TLS can still try again with it
    if (!request.secure && !config.insecure_link)
    {
        return error_response(403, "tls_required");
    }

    json body = ansekai::core::parse_json(request.body);
    auto ticket = host().take_ticket(body.is_object() ? text_field(body, "ticket") : "");
    auto *table = sessions.load();

    if (!ticket || !table)
    {
        return error_response(401, "invalid_ticket");
    }

    auto room = host().find(ticket->room);

    if (!room || room->finished)
    {
        return error_response(404, "room_not_found");
    }

    if (room->connection.mode == "websocket" || room->connection.mode == "webtransport")
    {
        return error_response(409, "room_wants_websocket");
    }

    // The room says how its players talk, the rest of the access is the one of its game
    auto access = std::optional(room->access);

    access->mode = room->connection.mode;
    access->delivery = room->connection.delivery;
    access->encryption = room->connection.encryption;
    access->key_exchange = room->connection.key_exchange;

    return ansekai::players::link_session(config, *table, request, *access, socket_key(ticket->room, ticket->player));
}

/**
 * Remember the sessions of TCP and UDP
 */
void ansekai::rooms::watch_sessions(link::SessionTable &table)
{
    sessions = &table;
}
