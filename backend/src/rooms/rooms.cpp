#include "anteiku/rooms/rooms.hpp"

#include "anteiku/auth/crypto.hpp"
#include "anteiku/auth/plans.hpp"
#include "anteiku/core/thread_pool.hpp"
#include "anteiku/data/data.hpp"
#include "anteiku/link/sessions.hpp"
#include "anteiku/logs/logs.hpp"
#include "anteiku/players/players.hpp"
#include "anteiku/players/routes.hpp"
#include "anteiku/plugins/vm.hpp"
#include "anteiku/realtime/hub.hpp"
#include "anteiku/realtime/routes.hpp"
#include "anteiku/site/site.hpp"
#include "anteiku/usage/cpu.hpp"
#include "anteiku/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <stop_token>
#include <thread>
#include <unordered_map>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::db::DatabaseError;
using anteiku::db::Transaction;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::plugins::LoopMachine;
using anteiku::plugins::Outcome;
using anteiku::plugins::Tick;
using anteiku::plugins::TickResult;
using anteiku::realtime::Channel;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr unsigned kThreads = 4; // Their own threads, like loops, a busy room can't slow down the API
constexpr std::size_t kQueue = 4096;
constexpr std::size_t kMaxEvents = 1024;        // Waiting in one room, a flood of messages is dropped above this
constexpr std::size_t kEventsInStep = 256;      // Run before one tick, the rest wait for the next one
constexpr int kMaxStrikes = 5;                  // Failures in a row, then the room ends
constexpr std::chrono::microseconds kMaxTickBudget(50000);
constexpr std::chrono::microseconds kEventBudget(20000);
constexpr std::chrono::microseconds kStartBudget(100000);
constexpr std::chrono::milliseconds kQuietCheck(250); // A room that ticks once a second still hears its players this often
constexpr std::chrono::seconds kTicketLife(60);
constexpr std::size_t kMaxWaitingLogs = 2000;
constexpr int kLogsInSecond = 20;

namespace
{
    std::atomic<anteiku::link::SessionTable *> sessions{nullptr}; // TCP and UDP clients of rooms live there

    std::string socket_key(const std::string &room, const std::string &player)
    {
        return std::string(anteiku::rooms::kSocketPrefix) + room + ":" + player;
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

    struct Event
    {
        std::string phase; // join, leave or message
        std::string player;
        std::string message;
    };

    class Room final : public anteiku::plugins::RoomLink
    {
    public:
        std::string id;
        std::string game_id;
        std::string template_name;
        std::string region;
        std::shared_ptr<const std::string> bytecode;
        std::string data = "null";
        int rate = 1;
        int max_players = 16;
        std::optional<std::chrono::seconds> empty_close;
        anteiku::rooms::Connection connection;
        Clock::time_point closes_at;

        // Only the job that holds busy touches these
        std::unique_ptr<LoopMachine> machine;
        bool started = false;
        int strikes = 0;
        int64_t ticks = 0;
        Clock::time_point last_tick = Clock::now();
        Clock::time_point log_window = Clock::now();
        int log_lines = 0;

        std::atomic<bool> busy{false};
        std::atomic<bool> finished{false};
        std::atomic<std::size_t> memory{0};
        std::atomic<int64_t> metered_at{0};

        mutable std::mutex mutex;
        std::set<std::string> allowed;                                // Empty lets every player of the game in
        std::map<std::string, std::weak_ptr<Channel>> connected;
        std::set<std::string> kicked;                                 // Their sockets close, they can join again
        std::deque<Event> events;
        Clock::time_point empty_since = Clock::now();
        bool closing = false;
        std::string close_reason;
        std::string close_result = "null";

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

            {
                std::scoped_lock lock(mutex);
                auto found = connected.find(player);

                if (found == connected.end())
                {
                    return false;
                }

                channel = found->second.lock();
            }

            if (channel)
            {
                channel->send(R"({"event":"room.message","data":)" + text + "}");
            }

            return channel != nullptr;
        }

        void room_broadcast(const std::string &text) override
        {
            for (const auto &channel : channels())
            {
                channel->send(R"({"event":"room.message","data":)" + text + "}");
            }
        }

        bool room_kick(const std::string &player) override
        {
            std::shared_ptr<Channel> channel;

            {
                std::scoped_lock lock(mutex);
                auto found = connected.find(player);

                if (found == connected.end())
                {
                    return false;
                }

                channel = found->second.lock();
                connected.erase(found);
                kicked.insert(player);
                events.push_back({"leave", player, ""});
            }

            if (channel)
            {
                channel->send(R"({"event":"room.kicked"})");
            }

            drop_sessions(id, {player});

            return true;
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

    // Each moment counts once, even if the regular count and the last one of a room meet
    void meter_room(Room &room)
    {
        int64_t now = clock_milliseconds();
        int64_t from = room.metered_at.exchange(now);

        if (from != 0 && now > from)
        {
            anteiku::usage::meter().add_loop_memory(room.game_id, static_cast<int64_t>(room.memory.load()) * (now - from) / 1000);
        }
    }

    // Keeps the time of every open room of this server, the work happens on the threads of the pool
    class Host
    {
    public:
        Host() : pool_(kThreads, kQueue), timer_([this](std::stop_token stop) { schedule(stop); })
        {
        }

        void start(std::shared_ptr<Room> room)
        {
            std::scoped_lock lock(mutex_);

            rooms_.insert_or_assign(room->id, room);
            queue_.emplace(Clock::now(), std::move(room));
            wake_.notify_all();
        }

        std::shared_ptr<Room> find(const std::string &id)
        {
            std::scoped_lock lock(mutex_);
            auto found = rooms_.find(id);

            return found != rooms_.end() ? found->second : nullptr;
        }

        std::vector<std::shared_ptr<Room>> of_game(const std::string &game_id)
        {
            std::scoped_lock lock(mutex_);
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

        std::vector<std::shared_ptr<Room>> all()
        {
            std::scoped_lock lock(mutex_);
            std::vector<std::shared_ptr<Room>> rooms;

            for (const auto &[id, room] : rooms_)
            {
                rooms.push_back(room);
            }

            return rooms;
        }

        std::string give_ticket(const std::string &room, const std::string &player)
        {
            std::string ticket = anteiku::auth::random_token(24);
            std::scoped_lock lock(mutex_);

            // Old tickets go when new ones come, nobody has to sweep them
            std::erase_if(tickets_, [](const auto &entry) { return entry.second.expires < Clock::now(); });
            tickets_[ticket] = {room, player, Clock::now() + kTicketLife};

            return ticket;
        }

        std::optional<Ticket> take_ticket(const std::string &ticket)
        {
            std::scoped_lock lock(mutex_);
            auto found = tickets_.find(ticket);

            if (found == tickets_.end() || found->second.expires < Clock::now())
            {
                return std::nullopt;
            }

            Ticket taken = found->second;

            tickets_.erase(found);

            return taken;
        }

        void log(const Room &room, bool failed, std::string message)
        {
            std::scoped_lock lock(log_mutex_);

            if (logs_.size() < kMaxWaitingLogs)
            {
                logs_.push_back({room.game_id, room.template_name, failed, std::move(message)});
            }
        }

        std::vector<anteiku::logs::Line> take_logs()
        {
            std::scoped_lock lock(log_mutex_);

            return std::exchange(logs_, {});
        }

    private:
        void schedule(std::stop_token stop);
        void work(const std::shared_ptr<Room> &room);
        void step(const std::shared_ptr<Room> &room, const Tick &tick);
        void finish(const std::shared_ptr<Room> &room, const std::string &reason, const std::string &result);

        std::mutex mutex_;
        std::condition_variable_any wake_;
        std::multimap<Clock::time_point, std::shared_ptr<Room>> queue_;
        std::unordered_map<std::string, std::shared_ptr<Room>> rooms_;
        std::unordered_map<std::string, Ticket> tickets_;

        std::mutex log_mutex_;
        std::vector<anteiku::logs::Line> logs_;

        anteiku::core::ThreadPool pool_;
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

        return room.machine && !room.machine->has("tick") ? std::min(period, std::chrono::duration_cast<Clock::duration>(kQuietCheck)) : period;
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

            if (!room->busy.exchange(true) && !pool_.submit([this, room] { work(room); }))
            {
                room->busy = false;
            }

            Clock::duration period = period_of(*room);
            Clock::time_point next = due + period;

            // A server that fell behind doesn't try to catch up, those ticks are gone
            queue_.emplace(next < Clock::now() ? Clock::now() + period : next, std::move(room));
        }
    }

    // One step is one transaction, like a step of a loop
    void Host::step(const std::shared_ptr<Room> &room, const Tick &tick)
    {
        auto &database = anteiku::db::thread_connection();
        std::optional<Transaction> transaction;
        std::optional<anteiku::realtime::HeldChanges> changes;
        Tick running = tick;

        running.before_data = [&]
        {
            transaction.emplace(database);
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
            catch (const DatabaseError &)
            {
                result.outcome = Outcome::Crashed;
                result.error = "the database refused the changes";
            }
        }

        changes.reset();
        transaction.reset();

        bool crashed = result.outcome != Outcome::Done && result.outcome != Outcome::Failed;

        anteiku::usage::meter().add_tick(room->game_id, crashed, result.micros, result.cpu_micros, tick.phase == "tick");
        room->memory = room->machine->memory();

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
        std::string text = json{{"event", "room.closed"}, {"reason", reason}, {"result", json::parse(result, nullptr, false)}}.dump();

        for (const auto &channel : room->channels())
        {
            channel->send(text);
        }

        drop_sessions(room->id, room->room_players());
        meter_room(*room);
        room->machine.reset();
        room->finished = true;

        {
            std::scoped_lock lock(mutex_);

            rooms_.erase(room->id);
        }

        try
        {
            anteiku::db::thread_connection().query("UPDATE rooms SET open = false, closed_at = now(), close_reason = $2, result = $3::jsonb, players = 0 WHERE id = $1",
                                                   {room->id, reason, result});
        }
        catch (const std::exception &error)
        {
            std::cerr << "room close failed: " << error.what() << std::endl;
        }

        log(*room, false, "closed: " + reason);
    }

    void Host::work(const std::shared_ptr<Room> &room)
    {
        anteiku::usage::cpu::Scope cpu(room->game_id);

        try
        {
            if (!room->started)
            {
                room->started = true;

                auto access = anteiku::players::find_access_by_id(anteiku::db::thread_connection(), room->game_id, "plugins");

                if (!access)
                {
                    finish(room, "the game is gone", "null");
                    room->busy = false;
                    return;
                }

                room->machine = std::make_unique<LoopMachine>(*access, room->template_name, *room->bytecode, room.get());

                if (!room->machine->error().empty())
                {
                    log(*room, true, room->machine->error());
                    finish(room, "error: " + room->machine->error(), "null");
                    room->busy = false;
                    return;
                }

                room->memory = room->machine->memory();
                room->metered_at = clock_milliseconds();
                log(*room, false, "opened");
                step(room, {.phase = "start", .player = "", .message = "", .budget = kStartBudget});
            }

            // Players that went away without saying so leave now
            std::vector<Event> events;
            bool someone = false;

            {
                std::scoped_lock lock(room->mutex);

                for (auto entry = room->connected.begin(); entry != room->connected.end();)
                {
                    if (entry->second.expired())
                    {
                        room->events.push_back({"leave", entry->first, ""});
                        entry = room->connected.erase(entry);
                    }
                    else
                    {
                        ++entry;
                    }
                }

                while (!room->events.empty() && events.size() < kEventsInStep)
                {
                    events.push_back(std::move(room->events.front()));
                    room->events.pop_front();
                }

                someone = !room->connected.empty();

                if (someone)
                {
                    room->empty_since = Clock::now();
                }
            }

            int playing = 0;

            for (const Event &event : events)
            {
                if (room->machine && room->machine->has(event.phase))
                {
                    step(room, {.phase = event.phase, .player = event.player, .message = event.message, .budget = kEventBudget});
                }

                playing += event.phase == "join" || event.phase == "leave" ? 1 : 0;
            }

            // The count of the record only changes with the players
            if (playing > 0)
            {
                anteiku::db::thread_connection().query("UPDATE rooms SET players = $2 WHERE id = $1", {room->id, std::to_string(room->room_players().size())});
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
        }
        catch (const std::exception &error)
        {
            finish(room, std::string("error: ") + error.what(), "null");
        }

        room->busy = false;
    }

    std::shared_ptr<const std::string> compiled(Database &database, const std::string &template_id, int version)
    {
        static std::mutex mutex;
        static std::map<std::pair<std::string, int>, std::shared_ptr<const std::string>> cache;

        std::pair key(template_id, version);

        {
            std::scoped_lock lock(mutex);

            if (auto found = cache.find(key); found != cache.end())
            {
                return found->second;
            }
        }

        auto rows = database.query("SELECT source FROM room_template_versions WHERE template_id = $1 AND version = $2", {template_id, std::to_string(version)});

        if (rows.empty())
        {
            return nullptr;
        }

        auto code = anteiku::plugins::compile(*rows.front()[0]);

        if (!code.error.empty())
        {
            return nullptr;
        }

        auto bytecode = std::make_shared<const std::string>(std::move(code.bytecode));
        std::scoped_lock lock(mutex);

        cache.insert_or_assign(key, bytecode);

        return bytecode;
    }

    bool is_uuid(std::string_view text)
    {
        if (text.size() != 36)
        {
            return false;
        }

        for (std::size_t index = 0; index < text.size(); index++)
        {
            bool dash = index == 8 || index == 13 || index == 18 || index == 23;

            if (dash ? text[index] != '-' : !std::isxdigit(static_cast<unsigned char>(text[index])))
            {
                return false;
            }
        }

        return true;
    }

    // room:<room>:<player>, the game of a socket of a room
    std::optional<std::pair<std::string, std::string>> socket_target(const std::string &socket_game)
    {
        if (!socket_game.starts_with(anteiku::rooms::kSocketPrefix))
        {
            return std::nullopt;
        }

        std::string rest = socket_game.substr(anteiku::rooms::kSocketPrefix.size());
        auto split = rest.find(':');

        if (split == std::string::npos)
        {
            return std::nullopt;
        }

        return std::pair(rest.substr(0, split), rest.substr(split + 1));
    }

} // namespace

/**
 * Open a room from a template
 */
std::expected<std::string, std::string> anteiku::rooms::open(Database &database, const std::string &game_id, const std::string &template_name, const Options &options)
{
    auto rows = database.query("SELECT t.id, t.live_version, t.tick_rate, t.max_players, t.empty_close, t.lifetime, u.plan, t.mode, t.delivery, t.encryption, t.key_exchange FROM room_templates t "
                               "JOIN games g ON g.id = t.game_id JOIN users u ON u.id = g.owner_id WHERE t.game_id = $1 AND t.name = $2",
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

    auto plan = *anteiku::auth::find_plan(*row[6]);
    auto settings = anteiku::site::settings();

    if (!options.region.empty() && options.region != settings->region)
    {
        return std::unexpected("region_unavailable");
    }

    if (static_cast<int>(host().of_game(game_id).size()) >= plan.max_rooms)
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

    int version = std::stoi(*row[1]);
    auto bytecode = compiled(database, *row[0], version);

    if (!bytecode)
    {
        return std::unexpected("template_not_published");
    }

    // A plan with a lower limit than the template ticks at its own limit
    int rate = std::min(std::stoi(*row[2]), plan.max_room_tick_rate);
    auto room = std::make_shared<Room>();

    room->id = *database.query("INSERT INTO rooms (game_id, template_id, template_name, version, node, region, tick_rate, closes_at) "
                               "VALUES ($1, $2, $3, $4, $5, $6, $7, now() + $8::int * interval '1 second') RETURNING id",
                               {game_id, *row[0], template_name, std::to_string(version), settings->node_name, settings->region, std::to_string(rate), std::to_string(lifetime)})
                        .front()[0];

    for (const std::string &player : options.players)
    {
        database.query("INSERT INTO room_players (room_id, player_id) VALUES ($1, $2) ON CONFLICT DO NOTHING", {room->id, player});
    }

    room->game_id = game_id;
    room->template_name = template_name;
    room->region = settings->region;
    room->bytecode = std::move(bytecode);
    room->data = options.data;
    room->rate = rate;
    room->max_players = std::stoi(*row[3]);
    room->connection = {*row[7], *row[8], *row[9], *row[10]};
    room->closes_at = Clock::now() + std::chrono::seconds(lifetime);
    room->allowed = {options.players.begin(), options.players.end()};

    if (row[4])
    {
        room->empty_close = std::chrono::seconds(std::stoll(*row[4]));
    }

    std::string id = room->id;

    host().start(std::move(room));

    return id;
}

/**
 * Let a player into a room
 */
bool anteiku::rooms::add_player(Database &database, const std::string &game_id, const std::string &room_id, const std::string &player_id)
{
    auto room = host().find(room_id);

    if (!room || room->game_id != game_id || room->finished)
    {
        return false;
    }

    database.query("INSERT INTO room_players (room_id, player_id) VALUES ($1, $2) ON CONFLICT (room_id, player_id) DO UPDATE SET added_at = now()", {room_id, player_id});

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
bool anteiku::rooms::close(const std::string &game_id, const std::string &room_id, const std::string &reason, const std::string &result)
{
    auto room = host().find(room_id);

    if (!room || room->game_id != game_id)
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
std::vector<anteiku::rooms::Summary> anteiku::rooms::open_rooms(const std::string &game_id)
{
    std::vector<Summary> rooms;

    for (const auto &room : host().of_game(game_id))
    {
        rooms.push_back({room->id, room->template_name, static_cast<int>(room->room_players().size()), room->region});
    }

    return rooms;
}

/**
 * End every room of a game
 */
void anteiku::rooms::stop_game(const std::string &game_id)
{
    for (const auto &room : host().of_game(game_id))
    {
        close(game_id, room->id, "the game is stopped");
    }
}

/**
 * Close the records of rooms that this server had when it stopped
 */
void anteiku::rooms::forget_lost(Database &database)
{
    database.query("UPDATE rooms SET open = false, closed_at = now(), close_reason = 'the server stopped', players = 0 WHERE open AND node = $1",
                   {anteiku::site::settings()->node_name});
}

/**
 * Let a player in or out of a room, the join gives the ticket of the socket
 */
std::expected<std::string, std::string> anteiku::rooms::join(const std::string &game_id, const std::string &room_id, const std::string &player_id)
{
    auto room = host().find(room_id);

    if (!room || room->game_id != game_id || room->finished)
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
    }

    return host().give_ticket(room_id, player_id);
}

/**
 * Describe an open room for a client
 */
std::optional<std::string> anteiku::rooms::describe(const std::string &game_id, const std::string &room_id)
{
    auto room = host().find(room_id);

    if (!room || room->game_id != game_id || room->finished)
    {
        return std::nullopt;
    }

    auto left = std::chrono::duration_cast<std::chrono::seconds>(room->closes_at - Clock::now()).count();

    return json{{"id", room->id},
                {"template", room->template_name},
                {"region", room->region},
                {"tickRate", room->rate},
                {"players", room->room_players().size()},
                {"maxPlayers", room->max_players},
                {"closesIn", std::max<int64_t>(left, 0)},
                {"connection", {{"mode", room->connection.mode}, {"delivery", room->connection.delivery}, {"encryption", room->connection.encryption}, {"keyExchange", room->connection.key_exchange}}}}
        .dump();
}

/**
 * Answer the upgrade of a socket of a room
 */
Response anteiku::rooms::socket_accept(const Request &request, std::string &socket_game)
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
    // What a player says to its room, the same on every connection: hello, message or leave
    json answer(const std::string &socket_game, const std::shared_ptr<Channel> &channel, const std::string &type, const json *data)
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
            auto [entry, added] = room->connected.insert_or_assign(player, channel);

            if (added)
            {
                room->events.push_back({"join", player, ""});
            }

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

        if (type == "message")
        {
            std::string text = data ? data->dump() : "null";

            if (!data || !anteiku::data::storable(*data) || text.size() > anteiku::data::kMaxValueSize)
            {
                return status(400, {{"error", "invalid_message"}});
            }

            // A flood waits for nothing, the room can only run so much
            if (room->events.size() >= kMaxEvents)
            {
                return status(429, {{"error", "room_busy"}});
            }

            room->events.push_back({"message", player, text});

            return status(202, json::object());
        }

        if (type == "leave")
        {
            room->connected.erase(player);
            room->events.push_back({"leave", player, ""});

            return status(200, json::object());
        }

        return status(404, {{"error", "unknown_type"}});
    }
} // namespace

/**
 * Run a message of a WebSocket of a room
 */
std::string anteiku::rooms::socket_message(const std::string &socket_game, const std::shared_ptr<Channel> &channel, std::string_view message)
{
    json body = json::parse(message, nullptr, false);
    json id = body.is_object() ? body.value("id", json(nullptr)) : json(nullptr);
    std::string type = body.is_object() ? body.value("type", std::string()) : "";
    auto data = body.is_object() ? body.find("data") : body.end();

    return json{{"id", id}, {"reply", answer(socket_game, channel, type, body.is_object() && data != body.end() ? &*data : nullptr)}}.dump();
}

/**
 * Run a message of a TCP or UDP client of a room, it calls like the modules do: the type is the method and the data is in the params
 */
std::string anteiku::rooms::link_message(const std::string &socket_game, const std::shared_ptr<Channel> &channel, std::string_view message)
{
    json body = json::parse(message, nullptr, false);
    std::string type = body.is_object() ? body.value("method", std::string()) : "";
    auto params = body.is_object() ? body.find("params") : body.end();
    bool given = body.is_object() && params != body.end() && params->is_object() && params->contains("data");

    return answer(socket_game, channel, type, given ? &(*params)["data"] : nullptr).dump();
}

/**
 * Should a socket of a room close now
 */
bool anteiku::rooms::socket_closed(const std::string &socket_game)
{
    auto target = socket_target(socket_game);
    auto room = target ? host().find(target->first) : nullptr;

    if (!room || room->finished)
    {
        return true;
    }

    std::scoped_lock lock(room->mutex);

    return room->kicked.contains(target->second);
}

/**
 * Count the memory that open rooms held since the last time
 */
void anteiku::rooms::meter_memory()
{
    for (const auto &room : host().all())
    {
        meter_room(*room);
    }
}

/**
 * Write the waiting log lines
 */
void anteiku::rooms::flush_logs(Database &database)
{
    run_drops();

    auto lines = host().take_logs();

    if (!lines.empty())
    {
        anteiku::logs::write(database, "room", lines);
    }
}

/**
 * Hand out a key of TCP or UDP for a ticket of a room
 */
Response anteiku::rooms::open_link(const core::Config &config, const Request &request)
{
    // Checked before the ticket is used, a client that missed TLS can still try again with it
    if (!request.secure && !config.insecure_link)
    {
        return error_response(403, "tls_required");
    }

    json body = json::parse(request.body, nullptr, false);
    auto ticket = host().take_ticket(body.is_object() ? body.value("ticket", std::string()) : "");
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

    if (room->connection.mode == "websocket")
    {
        return error_response(409, "room_wants_websocket");
    }

    auto access = anteiku::players::find_access_by_id(anteiku::db::thread_connection(), room->game_id, "plugins");

    if (!access)
    {
        return error_response(404, "room_not_found");
    }

    // The room says how its players talk, the rest of the access is the one of its game
    access->mode = room->connection.mode;
    access->delivery = room->connection.delivery;
    access->encryption = room->connection.encryption;
    access->key_exchange = room->connection.key_exchange;

    return anteiku::players::link_session(config, *table, request, *access, socket_key(ticket->room, ticket->player));
}

/**
 * Remember the sessions of TCP and UDP
 */
void anteiku::rooms::watch_sessions(link::SessionTable &table)
{
    sessions = &table;
}
