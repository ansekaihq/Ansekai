#include "ansekai/loops/loops.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/core/crashes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/kumi/graph.hpp"
#include "ansekai/core/allowance.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/jams/jams.hpp"
#include "ansekai/logs/logs.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/plugins/code_cache.hpp"
#include "ansekai/plugins/vm.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/usage/cpu.hpp"
#include "ansekai/usage/spend.hpp"
#include "ansekai/usage/usage.hpp"
#include "ansekai/metrics/metrics.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::plugins::LoopMachine;
using ansekai::plugins::Outcome;
using ansekai::plugins::Tick;
using ansekai::plugins::TickResult;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxSourceSize = 64 * 1024;
constexpr std::size_t kMaxNameSize = 64;
constexpr int kMaxLoopsInGame = 50;
constexpr int kKeptVersions = 30;
constexpr int kMaxTickRate = 60;
constexpr int kMaxStrikes = 5; // Failures in a row, then the loop stops, it would only fill the logs
constexpr unsigned kThreads = 4; // Their own threads, a busy loop can't slow down the API
constexpr std::size_t kQueue = 1024;
constexpr std::size_t kQueueOfGame = 128; // A game has at most 100 loops, each waits once
constexpr unsigned kThreadsOfGame = 2;
constexpr int64_t kLeastHeld = 500000;    // Microseconds of threads the loops of a game may hold in a second, waits for the database too,
constexpr int64_t kMostHeld = 2000000;    // ten times the code time of the plan in between, all its threads at most
constexpr std::chrono::seconds kQuietTurn(1); // A loop that had no turn this long gets one next to the busy ones of its game
constexpr std::size_t kMaxWaitingLogs = 2000;
constexpr int kLogsInSecond = 20;
constexpr std::chrono::microseconds kMaxTickBudget(50000);
constexpr std::chrono::microseconds kStartBudget(100000);
constexpr std::chrono::seconds kRestLook(10); // A loop whose code rests looks this often whether the rest is over
constexpr std::chrono::seconds kBudgetWindow(1);
constexpr std::chrono::milliseconds kStopCheck(5);
constexpr const char *kStartedMessage = "started";

namespace
{
    struct Instance
    {
        std::string id;
        std::string game_id;
        std::string name;
        int version = 0;
        std::shared_ptr<const std::string> bytecode;
        std::atomic<int> rate{1};
        std::atomic<int> budget_ms{0}; // What the plan gives the game in a second

        std::unique_ptr<LoopMachine> machine; // Only the job that holds busy touches this
        std::atomic<bool> busy{false};
        std::atomic<bool> stopping{false};
        bool started = false;
        std::atomic<bool> finished{false};
        std::optional<Clock::time_point> rests_until; // The code of its game rests here (core/crashes), it looks again then
        bool rest_told = false; // Its owner can read why
        int strikes = 0;
        Clock::time_point last_tick = Clock::now();
        Clock::time_point last_turn = Clock::now();

        std::atomic<int64_t> ticks{0};
        std::atomic<int64_t> skipped{0}; // The tick before it wasn't done, or the game used up its second
        std::atomic<int64_t> errors{0};
        std::atomic<int64_t> micros{0};
        std::atomic<std::size_t> memory{0};
        std::atomic<int64_t> metered_at{0}; // Milliseconds of the clock, memory before this is paid for

        // Log lines of this second, a tick rate of 60 must not write 60 lines
        Clock::time_point log_window = Clock::now();
        int log_lines = 0;
    };

    struct Budget
    {
        Clock::time_point window = Clock::now();
        int64_t micros = 0;
        int64_t ticks = 0;
        int64_t last_micros = 0; // Of the second before, the panel shows these
        int64_t last_ticks = 0;
    };

    using LogLine = ansekai::logs::Line;

    // What the database says of a loop and what runs change together, one change after the other: a loop that ends by itself while its owner
    // publishes would write that nothing runs beside the version that just started
    std::mutex &turn_of(const std::string &loop_id)
    {
        static std::array<std::mutex, 64> turns;

        return turns[std::hash<std::string>()(loop_id) % turns.size()];
    }

    // Keeps the time of every running loop, the real work happens on the threads of the pool
    class Host
    {
    public:
        Host();

        void start(std::shared_ptr<Instance> instance);
        void stop(const std::string &id);
        void stop_game(const std::string &game_id);
        void set_rate(const std::string &id, int rate);
        std::shared_ptr<Instance> find(const std::string &id);
        void meter_memory();
        ansekai::loops::Live live(const std::string &game_id);
        void log(const Instance &instance, bool failed, std::string message);
        std::vector<LogLine> take_logs();
        void put_back_logs(std::vector<LogLine> lines);

    private:
        void schedule(std::stop_token stop);
        void work_in_turn(const std::shared_ptr<Instance> &instance);
        void work(const std::shared_ptr<Instance> &instance);
        void step(const std::shared_ptr<Instance> &instance, const std::string &phase, double seconds);
        bool has_budget(const Instance &instance);
        void spend(const Instance &instance, int64_t micros, bool tick);
        void give_up(const std::shared_ptr<Instance> &instance, const std::string &reason);
        void rest(const std::shared_ptr<Instance> &instance);
        bool leave(const std::shared_ptr<Instance> &instance);
        void let_go(const std::shared_ptr<Instance> &instance);

        std::mutex mutex_;
        std::condition_variable_any wake_;
        std::multimap<Clock::time_point, std::shared_ptr<Instance>> queue_;
        std::unordered_map<std::string, std::shared_ptr<Instance>> running_;

        std::mutex budget_mutex_;
        std::unordered_map<std::string, Budget> budgets_;
        ansekai::core::Allowance held_; // Threads a game holds, work and waits together

        std::mutex log_mutex_;
        std::vector<LogLine> logs_;

        ansekai::core::ThreadPool pool_;
        std::jthread timer_;
    };

    Host &host()
    {
        static Host value;

        return value;
    }

    Host::Host() : pool_(kThreads, {.queue = kQueue, .lane = kQueueOfGame, .group = 0, .running = kThreadsOfGame, .lane_running = 0}), timer_([this](std::stop_token stop) { schedule(stop); })
    {
    }

    void Host::start(std::shared_ptr<Instance> instance)
    {
        std::scoped_lock lock(mutex_);

        // A new version takes the place of the old one, which still says goodbye
        if (auto old = running_.find(instance->id); old != running_.end())
        {
            old->second->stopping = true;
            queue_.emplace(Clock::now(), old->second);
        }

        running_.insert_or_assign(instance->id, instance);
        queue_.emplace(Clock::now(), std::move(instance));
        wake_.notify_all();
    }

    void Host::stop(const std::string &id)
    {
        std::scoped_lock lock(mutex_);

        if (auto found = running_.find(id); found != running_.end())
        {
            let_go(found->second);
            running_.erase(found);
        }
    }

    // By what runs here and not by what the database says of it
    void Host::stop_game(const std::string &game_id)
    {
        std::scoped_lock lock(mutex_);

        std::erase_if(running_, [&](const auto &entry)
        {
            if (entry.second->game_id != game_id)
            {
                return false;
            }

            let_go(entry.second);
            return true;
        });
    }

    // A slow loop can't make the owner wait for its next tick, and it stops paying now. The caller holds the mutex
    void Host::let_go(const std::shared_ptr<Instance> &instance)
    {
        instance->stopping = true;
        queue_.emplace(Clock::now(), instance);
        wake_.notify_all();
    }

    // A loop that ended by itself, false when another version runs in its place or its owner stopped it
    bool Host::leave(const std::shared_ptr<Instance> &instance)
    {
        std::scoped_lock lock(mutex_);
        auto found = running_.find(instance->id);

        if (found == running_.end() || found->second != instance)
        {
            return false;
        }

        running_.erase(found);

        return true;
    }

    void Host::set_rate(const std::string &id, int rate)
    {
        std::scoped_lock lock(mutex_);

        if (auto found = running_.find(id); found != running_.end())
        {
            found->second->rate = rate;
        }
    }

    int64_t clock_milliseconds()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
    }

    // Each moment counts once, even if the regular count and the last one of a loop meet
    void meter_instance(Instance &instance)
    {
        int64_t now = clock_milliseconds();
        int64_t from = instance.metered_at.exchange(now);

        if (from != 0 && now > from)
        {
            ansekai::usage::meter().add_loop_memory(instance.game_id, static_cast<int64_t>(instance.memory.load()) * (now - from) / 1000);
        }
    }

    void Host::meter_memory()
    {
        std::vector<std::shared_ptr<Instance>> running;

        {
            std::scoped_lock lock(mutex_);

            for (const auto &[id, instance] : running_)
            {
                running.push_back(instance);
            }
        }

        for (const auto &instance : running)
        {
            meter_instance(*instance);
        }
    }

    std::shared_ptr<Instance> Host::find(const std::string &id)
    {
        std::scoped_lock lock(mutex_);
        auto found = running_.find(id);

        return found == running_.end() ? nullptr : found->second;
    }

    void Host::log(const Instance &instance, bool failed, std::string message)
    {
        std::scoped_lock lock(log_mutex_);

        if (logs_.size() < kMaxWaitingLogs)
        {
            logs_.push_back({instance.game_id, instance.name, failed, std::move(message)});
        }
    }

    std::vector<LogLine> Host::take_logs()
    {
        std::scoped_lock lock(log_mutex_);

        return std::exchange(logs_, {});
    }

    void Host::put_back_logs(std::vector<LogLine> lines)
    {
        std::scoped_lock lock(log_mutex_);

        for (LogLine &line : lines)
        {
            if (logs_.size() < kMaxWaitingLogs)
            {
                logs_.push_back(std::move(line));
            }
        }
    }

    // The next tick counts from the last one and not from now, so a rate stays right over time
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

            auto instance = first->second;

            queue_.erase(first);

            if (instance->finished)
            {
                continue;
            }

            if (instance->busy.exchange(true))
            {
                instance->skipped++;
            }
            else if (!pool_.submit(instance->game_id, [this, instance] { work_in_turn(instance); }))
            {
                instance->busy = false;
                instance->skipped++;
            }

            Clock::duration period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / instance->rate));
            Clock::time_point next = due + period;

            // A server that fell behind doesn't try to catch up, those ticks are gone
            if (next < Clock::now())
            {
                next = Clock::now() + period;
            }

            // A loop that is leaving comes back soon, without spinning while its last tick ends
            queue_.emplace(instance->stopping ? Clock::now() + kStopCheck : next, std::move(instance));
        }
    }

    bool Host::has_budget(const Instance &instance)
    {
        std::scoped_lock lock(budget_mutex_);
        Budget &budget = budgets_[instance.game_id];

        if (Clock::now() - budget.window >= kBudgetWindow)
        {
            // A second without any tick in between was quiet
            bool next = Clock::now() - budget.window < 2 * kBudgetWindow;

            budget.last_micros = next ? budget.micros : 0;
            budget.last_ticks = next ? budget.ticks : 0;
            budget.window = Clock::now();
            budget.micros = 0;
            budget.ticks = 0;
        }

        return budget.micros < instance.budget_ms * 1000;
    }

    void Host::spend(const Instance &instance, int64_t micros, bool tick)
    {
        std::scoped_lock lock(budget_mutex_);
        Budget &budget = budgets_[instance.game_id];

        budget.micros += micros;
        budget.ticks += tick ? 1 : 0;
    }

    ansekai::loops::Live Host::live(const std::string &game_id)
    {
        ansekai::loops::Live result;

        {
            std::scoped_lock lock(mutex_);

            for (const auto &[id, instance] : running_)
            {
                if (instance->game_id == game_id)
                {
                    result.running++;
                    result.memory += static_cast<int64_t>(instance->memory.load());
                }
            }
        }

        std::scoped_lock lock(budget_mutex_);

        // Loops that stopped ticking leave old numbers behind
        if (auto found = budgets_.find(game_id); found != budgets_.end() && Clock::now() - found->second.window < 2 * kBudgetWindow && result.running > 0)
        {
            result.ticks = found->second.last_ticks;
            result.micros = found->second.last_micros;
        }

        return result;
    }

    // The owner sees why, and a server that starts doesn't bring this one back
    void Host::give_up(const std::shared_ptr<Instance> &instance, const std::string &reason)
    {
        log(*instance, true, "stopped: " + reason);

        {
            std::scoped_lock turn(turn_of(instance->id));

            if (leave(instance))
            {
                try
                {
                    ansekai::db::thread_connection().query("UPDATE loops SET running = false, last_error = $1 WHERE id = $2", {reason, instance->id});
                }
                catch (const std::exception &error)
                {
                    std::cerr << "loop stop failed: " << error.what() << std::endl;
                }
            }
        }

        meter_instance(*instance);
        instance->machine.reset();
        instance->finished = true;
    }

    // The code of its game rests on this server: the owner sees why, and the loop looks again in a while
    void Host::rest(const std::shared_ptr<Instance> &instance)
    {
        // Its owner stopped it, or a new version takes its place: there is nothing to say goodbye to
        if (instance->stopping)
        {
            instance->finished = true;
            return;
        }

        if (!instance->rests_until)
        {
            log(*instance, true, std::string("waits: ") + ansekai::core::crashes::kRests);
        }

        instance->rests_until = Clock::now() + kRestLook;

        // Again with the next look when the database is away now
        if (!instance->rest_told)
        {
            ansekai::db::thread_connection().query("UPDATE loops SET last_error = $1 WHERE id = $2", {ansekai::core::crashes::kRests, instance->id});
            instance->rest_told = true;
        }
    }

    // One step is one transaction, but only a step that reaches data pays for it
    void Host::step(const std::shared_ptr<Instance> &instance, const std::string &phase, double seconds)
    {
        std::optional<Transaction> transaction;
        std::optional<ansekai::realtime::HeldChanges> changes;

        Tick tick;

        tick.phase = phase;
        tick.seconds = seconds;
        tick.count = instance->ticks;
        tick.rate = instance->rate;
        tick.budget = phase == "tick" ? std::min(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::duration<double>(0.5 / tick.rate)), kMaxTickBudget) : kStartBudget;
        tick.before_data = [&]
        {
            transaction.emplace(ansekai::db::thread_connection(), ansekai::plugins::step_limits(phase));
            changes.emplace();
        };

        TickResult result = instance->machine->step(tick);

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

        // What can still be undone goes before anything else touches this connection
        changes.reset();
        transaction.reset();

        bool crashed = result.outcome != Outcome::Done && result.outcome != Outcome::Failed;

        spend(*instance, result.micros, phase == "tick");
        ansekai::usage::meter().add_tick(instance->game_id, crashed, result.micros, result.cpu_micros);

        if (phase == "tick")
        {
            ansekai::metrics::tick(instance->game_id, std::chrono::microseconds(result.micros),
                                   result.outcome == Outcome::TimedOut || std::chrono::microseconds(result.micros) > tick.budget, crashed);
        }

        instance->memory = instance->machine->memory();

        if (phase == "tick")
        {
            instance->ticks++;
            instance->micros += result.micros;
        }

        if (Clock::now() - instance->log_window >= kBudgetWindow)
        {
            instance->log_window = Clock::now();
            instance->log_lines = 0;
        }

        for (std::string &line : result.logs)
        {
            if (instance->log_lines++ < kLogsInSecond)
            {
                log(*instance, false, std::move(line));
            }
        }

        if (result.outcome == Outcome::Failed && instance->log_lines++ < kLogsInSecond)
        {
            log(*instance, false, "fail: " + result.code);
        }

        if (!crashed)
        {
            instance->strikes = 0;
            return;
        }

        instance->errors++;

        if (instance->log_lines++ < kLogsInSecond)
        {
            log(*instance, true, result.error);
        }

        // A database that is slow or away, or data another run holds, is no bug of the code: the step is lost and the loop goes on
        if (result.waited_for_data)
        {
            return;
        }

        // Memory doesn't come back by itself, the state is unknown after that
        if (result.outcome == Outcome::OutOfMemory || ++instance->strikes >= kMaxStrikes)
        {
            give_up(instance, result.error);
        }
    }

    // A step as far as the game still has time on the threads, a loop that starts or ends always gets its turn
    void Host::work_in_turn(const std::shared_ptr<Instance> &instance)
    {
        if (!held_.left(instance->game_id, std::clamp<int64_t>(int64_t{instance->budget_ms} * 10000, kLeastHeld, kMostHeld), Clock::now() - instance->last_turn > kQuietTurn) &&
            instance->started && !instance->stopping)
        {
            instance->skipped++;
            instance->busy = false;
            return;
        }

        Clock::time_point from = Clock::now();

        instance->last_turn = from;
        work(instance);
        held_.spend(instance->game_id, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - from).count());
    }

    void Host::work(const std::shared_ptr<Instance> &instance)
    {
        ansekai::usage::cpu::Scope cpu(instance->game_id);

        try
        {
            if (!instance->started)
            {
                if (instance->rests_until && Clock::now() < *instance->rests_until && !instance->stopping)
                {
                    instance->busy = false;
                    return;
                }

                auto &database = ansekai::db::thread_connection();
                auto access = ansekai::players::find_access_by_id(database, instance->game_id, "plugins");

                // The loop stays on and starts by itself once the rest is over, its owner didn't stop it
                if (access && !access->stopped && ansekai::core::crashes::resting(instance->game_id, access->account))
                {
                    rest(instance);
                    instance->busy = false;
                    return;
                }

                instance->started = true;

                // Gone, or stopped while somebody started this
                if (!access || access->stopped)
                {
                    leave(instance);
                    instance->finished = true;
                    instance->busy = false;
                    return;
                }

                instance->machine = std::make_unique<LoopMachine>(*access, instance->name, *instance->bytecode);

                if (!instance->machine->error().empty())
                {
                    give_up(instance, instance->machine->error());
                    instance->busy = false;
                    return;
                }

                instance->memory = instance->machine->memory();
                instance->metered_at = clock_milliseconds();
                log(*instance, false, kStartedMessage);

                // The start of the code runs whatever becomes of this
                try
                {
                    database.query("UPDATE loops SET last_error = NULL WHERE id = $1", {instance->id});
                }
                catch (const DatabaseError &error)
                {
                    std::cerr << "the last error of a loop stays: " << error.what() << std::endl;
                }

                step(instance, "start", 0);
            }

            if (instance->finished || !instance->machine)
            {
                instance->busy = false;
                return;
            }

            if (instance->stopping)
            {
                step(instance, "stop", 0);
                meter_instance(*instance);
                instance->machine.reset();
                instance->finished = true;
                log(*instance, false, "stopped");
            }
            else if (!has_budget(*instance))
            {
                instance->skipped++;
            }
            else
            {
                Clock::time_point now = Clock::now();
                double seconds = std::chrono::duration<double>(now - instance->last_tick).count();

                instance->last_tick = now;
                step(instance, "tick", seconds);
            }
        }
        catch (const DatabaseError &error)
        {
            // The database is away for a moment: a loop that runs goes on, one that couldn't start tries again with its next tick
            if (error.passes())
            {
                instance->started = instance->machine != nullptr;
                std::cerr << "a step of a loop found no database: " << error.what() << std::endl;
            }
            else
            {
                give_up(instance, error.what());
            }
        }
        catch (const std::exception &error)
        {
            give_up(instance, error.what());
        }

        instance->busy = false;
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    int compiled_limit(int rate, const ansekai::auth::Plan &plan)
    {
        return std::clamp(rate, 1, std::min(plan.max_tick_rate, kMaxTickRate));
    }

    ansekai::plugins::Bytecode compile_version(Database &database, const std::string &loop_id, int version)
    {
        return ansekai::plugins::compiled(std::format("loop {} {}", loop_id, version), [&]() -> std::optional<std::string>
        {
            auto rows = database.query("SELECT source FROM loop_versions WHERE loop_id = $1 AND version = $2", {loop_id, std::to_string(version)});

            return rows.empty() ? std::nullopt : rows.front()[0];
        });
    }

    bool launch(Database &database, const std::string &loop_id)
    {
        auto rows = database.query("SELECT game_id, name, live_version, tick_rate FROM loops WHERE id = $1 AND live_version IS NOT NULL", {loop_id});

        if (rows.empty())
        {
            return false;
        }

        const Row &row = rows.front();
        auto bytecode = compile_version(database, loop_id, std::stoi(*row[2]));

        if (!bytecode)
        {
            return false;
        }

        auto plan = ansekai::jams::plan_of(database, *row[0]);
        auto instance = std::make_shared<Instance>();

        instance->id = loop_id;
        instance->game_id = *row[0];
        instance->name = *row[1];
        instance->version = std::stoi(*row[2]);
        instance->bytecode = std::move(bytecode);
        instance->rate = compiled_limit(std::stoi(*row[3]), plan);
        instance->budget_ms = plan.loop_budget_ms;

        host().start(std::move(instance));

        return true;
    }

    std::optional<std::string> panel_game(const Request &request, const std::string &game_id)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !is_uuid(game_id) || !ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id))
        {
            return std::nullopt;
        }

        return game_id;
    }

    json stats_of(const std::string &id)
    {
        auto instance = host().find(id);

        if (!instance)
        {
            return nullptr;
        }

        int64_t ticks = instance->ticks;

        return {{"ticks", ticks},
                {"skipped", instance->skipped.load()},
                {"errors", instance->errors.load()},
                {"averageMicros", ticks > 0 ? instance->micros.load() / ticks : 0},
                {"memory", instance->memory.load()}};
    }

#define ANSEKAI_LOOP_COLUMNS "id, name, tick_rate, running, live_version, last_error, to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

    json loop_json(const Row &row)
    {
        json loop = {{"id", *row[0]}, {"name", *row[1]}, {"tickRate", std::stoi(*row[2])}, {"running", *row[3] == "t"}, {"updatedAt", *row[6]}};

        loop["liveVersion"] = row[4] ? json(std::stoi(*row[4])) : json(nullptr);
        loop["lastError"] = row[5] ? json(*row[5]) : json(nullptr);
        loop["stats"] = stats_of(*row[0]);

        return loop;
    }

    json limits_json(const ansekai::auth::Plan &plan)
    {
        return {{"maxLoops", plan.max_loops}, {"maxTickRate", plan.max_tick_rate}, {"budgetMs", plan.loop_budget_ms}};
    }

    Response panel_list(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        json loops = json::array();

        for (const Row &row : database.query("SELECT " ANSEKAI_LOOP_COLUMNS " FROM loops WHERE game_id = $1 ORDER BY name", {*game}))
        {
            loops.push_back(loop_json(row));
        }

        json logs = json::array();

        for (json line : ansekai::logs::recent(database, "loop", *game))
        {
            line["loop"] = line["name"];
            line.erase("name");
            logs.push_back(std::move(line));
        }

        return {.body = json{{"loops", loops}, {"logs", logs}, {"plan", limits_json(ansekai::jams::plan_of(database, *game))}, {"dollarsPerMegabyteMinute", ansekai::usage::kDollarsPerMegabyteMinute}}.dump()};
    }

    Response panel_detail(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));
        std::string id = request.query_value("loopId");

        if (!game || !is_uuid(id))
        {
            return error_response(404, "loop_not_found");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT " ANSEKAI_LOOP_COLUMNS ", source, graph::text FROM loops WHERE id = $1 AND game_id = $2", {id, *game});

        if (rows.empty())
        {
            return error_response(404, "loop_not_found");
        }

        json loop = loop_json(rows.front());
        json versions = json::array();

        loop["source"] = *rows.front()[7];
        loop["graph"] = ansekai::kumi::graph_json(rows.front()[8]);

        // The code that is saved is the code that runs, a tool like the CLI publishes only what changed
        loop["savedIsLive"] = !database.query("SELECT 1 FROM loops l JOIN loop_versions v ON v.loop_id = l.id AND v.version = l.live_version WHERE l.id = $1 AND v.source = l.source", {id})
                                   .empty();

        for (const Row &row : database.query("SELECT version, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), graph IS NOT NULL FROM loop_versions WHERE loop_id = $1 ORDER BY version DESC", {id}))
        {
            versions.push_back({{"version", std::stoi(*row[0])}, {"createdAt", *row[1]}, {"kumi", *row[2] == "t"}});
        }

        loop["versions"] = versions;

        return {.body = json{{"loop", loop}, {"plan", limits_json(ansekai::jams::plan_of(database, *game))}, {"dollarsPerMegabyteMinute", ansekai::usage::kDollarsPerMegabyteMinute}}.dump()};
    }

    struct PanelCall
    {
        json body;
        std::string game;
        std::string loop;
    };

    std::optional<Response> read_panel_call(const Request &request, PanelCall &call)
    {
        call.body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !call.body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(call.body, "gameId"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        call.game = *game;
        call.loop = text_field(call.body, "loopId");

        if (!is_uuid(call.loop) || ansekai::db::thread_connection().query("SELECT 1 FROM loops WHERE id = $1 AND game_id = $2", {call.loop, call.game}).empty())
        {
            return error_response(404, "loop_not_found");
        }

        return std::nullopt;
    }

    Response code_error(std::string message)
    {
        return {.status = 400, .body = json{{"error", "code_error"}, {"message", std::move(message)}}.dump()};
    }

    // A good loop loads, offers a tick and doesn't reach data at the top
    std::optional<Response> check_code(const std::string &game, const std::string &name, const std::string &bytecode)
    {
        auto access = ansekai::players::find_access_by_id(ansekai::db::thread_connection(), game, "plugins");
        LoopMachine machine(*access, name, bytecode);

        if (!machine.error().empty())
        {
            return code_error(machine.error());
        }

        return std::nullopt;
    }

    Response panel_create(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(body, "gameId"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        std::string name = text_field(body, "name");
        std::string source = text_field(body, "source");
        auto rate = body.find("tickRate");

        if (name.size() > kMaxNameSize || !ansekai::data::valid_key(name))
        {
            return error_response(400, "invalid_name");
        }

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto graph = ansekai::kumi::read_graph(body);

        if (!graph.valid)
        {
            return error_response(400, "invalid_graph");
        }

        auto &database = ansekai::db::thread_connection();
        auto plan = ansekai::jams::plan_of(database, *game);
        int tick_rate = rate != body.end() && rate->is_number_integer() ? static_cast<int>(rate->get<int64_t>()) : 1;

        if (tick_rate < 1 || tick_rate > plan.max_tick_rate)
        {
            return error_response(400, "invalid_tick_rate");
        }

        ansekai::db::Transaction transaction(database);

        ansekai::db::line_up(database, "loops:" + *game);

        if (std::stoi(*database.query("SELECT count(*) FROM loops WHERE game_id = $1", {*game}).front()[0]) >= kMaxLoopsInGame)
        {
            return error_response(403, "too_many_loops");
        }

        try
        {
            auto rows = database.query("INSERT INTO loops (game_id, name, tick_rate, source, graph) VALUES ($1, $2, $3, $4, $5::jsonb) RETURNING id",
                                       {*game, name, std::to_string(tick_rate), source, graph.text});

            transaction.commit();

            return {.status = 201, .body = json{{"id", *rows.front()[0]}}.dump()};
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }

            return error_response(409, "name_taken");
        }
    }

    Response panel_save(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        std::string source = text_field(call.body, "source");

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto graph = ansekai::kumi::read_graph(call.body);

        if (!graph.valid)
        {
            return error_response(400, "invalid_graph");
        }

        // A save without a graph keeps the one there
        ansekai::db::thread_connection().query("UPDATE loops SET source = $1, graph = CASE WHEN $3 THEN $4::jsonb ELSE graph END, updated_at = now() WHERE id = $2",
                                               {source, call.loop, graph.present ? "true" : "false", graph.text});

        return {.body = "{}"};
    }

    // A running loop moves to the new code at once, its old state goes with the old code
    Response put_live(Database &database, const PanelCall &call, const std::string &name, const std::string &source, std::optional<int> version)
    {
        auto compiled = ansekai::plugins::compile_for(database, call.game, source);

        if (!compiled.error.empty())
        {
            return code_error(compiled.error);
        }

        if (auto stop = check_code(call.game, name, compiled.bytecode))
        {
            return *stop;
        }

        int live = version.value_or(0);
        std::scoped_lock turn(turn_of(call.loop));

        {
            Transaction transaction(database);

            if (!version)
            {
                live = std::stoi(*database.query("SELECT COALESCE(max(version), 0) + 1 FROM loop_versions WHERE loop_id = $1", {call.loop}).front()[0]);

                database.query("INSERT INTO loop_versions (loop_id, version, source, graph) VALUES ($1, $2, $3, (SELECT graph FROM loops WHERE id = $1))", {call.loop, std::to_string(live), source});
                database.query("DELETE FROM loop_versions WHERE loop_id = $1 AND version <= $2", {call.loop, std::to_string(live - kKeptVersions)});
            }

            database.query("UPDATE loops SET live_version = $1, updated_at = now() WHERE id = $2", {std::to_string(live), call.loop});
            transaction.commit();
        }

        if (host().find(call.loop))
        {
            launch(database, call.loop);
        }

        return {.body = json{{"liveVersion", live}}.dump()};
    }

    Response panel_publish(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto &database = ansekai::db::thread_connection();
        const auto row = database.query("SELECT name, source FROM loops WHERE id = $1", {call.loop}).front();

        return put_live(database, call, *row[0], *row[1], std::nullopt);
    }

    Response panel_rollback(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto version = call.body.find("version");

        if (version == call.body.end() || !version->is_number_integer())
        {
            return error_response(400, "invalid_version");
        }

        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT l.name, v.source FROM loop_versions v JOIN loops l ON l.id = v.loop_id WHERE v.loop_id = $1 AND v.version = $2", {call.loop, std::to_string(version->get<int64_t>())});

        if (rows.empty())
        {
            return error_response(404, "version_not_found");
        }

        return put_live(database, call, *rows.front()[0], *rows.front()[1], version->get<int>());
    }

    Response panel_start(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        std::scoped_lock turn(turn_of(call.loop));
        auto &database = ansekai::db::thread_connection();
        auto plan = ansekai::jams::plan_of(database, call.game);
        const auto rows = database.query("SELECT running, live_version, tick_rate FROM loops WHERE id = $1", {call.loop});

        // Another request deleted it while this one waited
        if (rows.empty())
        {
            return error_response(404, "loop_not_found");
        }

        const Row &row = rows.front();

        if (ansekai::usage::over_limit(call.game))
        {
            return error_response(403, "overage_limit");
        }

        if (!row[1])
        {
            return error_response(409, "not_published");
        }

        if (*row[0] == "t" && host().find(call.loop))
        {
            return {.body = "{}"};
        }

        if (std::stoi(*row[2]) > plan.max_tick_rate)
        {
            return error_response(403, "tick_rate_over_plan");
        }

        {
            ansekai::db::Transaction transaction(database);

            ansekai::db::line_up(database, "loops:" + call.game);

            if (std::stoi(*database.query("SELECT count(*) FROM loops WHERE game_id = $1 AND running AND id <> $2", {call.game, call.loop}).front()[0]) >= plan.max_loops)
            {
                return error_response(403, "too_many_running");
            }

            database.query("UPDATE loops SET running = true, last_error = NULL WHERE id = $1", {call.loop});
            transaction.commit();
        }

        launch(database, call.loop);

        return {.body = "{}"};
    }

    Response panel_stop(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        std::scoped_lock turn(turn_of(call.loop));

        ansekai::db::thread_connection().query("UPDATE loops SET running = false WHERE id = $1", {call.loop});
        host().stop(call.loop);

        return {.body = "{}"};
    }

    Response panel_rate(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto rate = call.body.find("tickRate");
        auto &database = ansekai::db::thread_connection();

        if (rate == call.body.end() || !rate->is_number_integer() || rate->get<int64_t>() < 1 || rate->get<int64_t>() > kMaxTickRate)
        {
            return error_response(400, "invalid_tick_rate");
        }

        if (rate->get<int64_t>() > ansekai::jams::plan_of(database, call.game).max_tick_rate)
        {
            return error_response(403, "tick_rate_over_plan");
        }

        int value = static_cast<int>(rate->get<int64_t>());

        database.query("UPDATE loops SET tick_rate = $1 WHERE id = $2", {std::to_string(value), call.loop});
        host().set_rate(call.loop, value);

        return {.body = "{}"};
    }

    Response panel_delete(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        std::scoped_lock turn(turn_of(call.loop));

        host().stop(call.loop);
        ansekai::db::thread_connection().query("DELETE FROM loops WHERE id = $1", {call.loop});

        return {.body = "{}"};
    }

    // Runs the text in the editor on real data for a start and one tick, then undoes every change
    Response panel_test(const Request &request)
    {
        PanelCall call;

        if (auto stop = read_panel_call(request, call))
        {
            return *stop;
        }

        auto &database = ansekai::db::thread_connection();
        std::string name = *database.query("SELECT name FROM loops WHERE id = $1", {call.loop}).front()[0];
        std::string source = text_field(call.body, "source");

        if (source.size() > kMaxSourceSize)
        {
            return error_response(413, "source_too_large");
        }

        auto compiled = ansekai::plugins::compile_for(database, call.game, source);

        if (!compiled.error.empty())
        {
            return code_error(compiled.error);
        }

        auto access = ansekai::players::find_access_by_id(database, call.game, "plugins");
        LoopMachine machine(*access, name, compiled.bytecode);

        if (!machine.error().empty())
        {
            return code_error(machine.error());
        }

        Transaction transaction(database);
        ansekai::realtime::HeldChanges changes;
        json logs = json::array();
        int64_t micros = 0;
        std::string outcome = "done";
        std::string message;

        for (const char *phase : {"start", "tick"})
        {
            Tick tick;

            tick.phase = phase;
            tick.seconds = phase == std::string("tick") ? 0.016 : 0;
            tick.rate = 60;
            tick.budget = kStartBudget;

            TickResult result = machine.step(tick);

            micros += result.micros;

            for (const std::string &line : result.logs)
            {
                logs.push_back(line);
            }

            if (result.outcome != Outcome::Done)
            {
                outcome = result.outcome == Outcome::Failed ? "failed" : result.outcome == Outcome::TimedOut ? "timeout" : result.outcome == Outcome::OutOfMemory ? "memory" : "crashed";
                message = result.outcome == Outcome::Failed ? result.code : result.error;
                break;
            }
        }

        return {.body = json{{"outcome", outcome}, {"message", message}, {"logs", logs}, {"micros", micros}, {"memory", machine.memory()}}.dump()};
    }
} // namespace

/**
 * Add the routes of /api/game/loops
 */
void ansekai::loops::add_routes(Router &router)
{
    auto add = [&router](const char *path, Response (*handler)(const Request &))
    {
        router.add("POST", path, handler, RouteMode::Blocking);
    };

    router.add("GET", "/api/game/loops", [](const Request &request) { return panel_list(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/loop", [](const Request &request) { return panel_detail(request); }, RouteMode::Blocking);

    add("/api/game/loops/create", panel_create);
    add("/api/game/loops/save", panel_save);
    add("/api/game/loops/publish", panel_publish);
    add("/api/game/loops/rollback", panel_rollback);
    add("/api/game/loops/start", panel_start);
    add("/api/game/loops/stop", panel_stop);
    add("/api/game/loops/rate", panel_rate);
    add("/api/game/loops/delete", panel_delete);
    add("/api/game/loops/test", panel_test);
}

/**
 * Start the loops that were running when the server stopped
 */
void ansekai::loops::resume(Database &database)
{
    // A game that was deleted or whose account is held stays quiet
    for (const Row &row : database.query("SELECT l.id FROM loops l JOIN games g ON g.id = l.game_id JOIN users u ON u.id = g.owner_id "
                                         "WHERE l.running AND l.live_version IS NOT NULL AND NOT " ANSEKAI_GAME_STOPPED("g", "u")))
    {
        launch(database, *row[0]);
    }
}

/**
 * Stop what a plan doesn't allow anymore
 */
void ansekai::loops::apply_plan(const std::string &owner_id)
{
    auto &database = ansekai::db::thread_connection();

    // What is stopped and dropped here doesn't come back by itself, so not for a plan this server doesn't know
    if (auto rows = database.query("SELECT plan FROM users WHERE id = $1", {ansekai::db::id(owner_id)}); rows.empty() || !ansekai::auth::find_plan(*rows.front()[0]))
    {
        return;
    }

    for (const Row &game : database.query("SELECT id FROM games WHERE owner_id = $1", {owner_id}))
    {
        auto plan = ansekai::jams::plan_of(database, *game[0]);
        int kept = 0;

        ansekai::cache::shrink_account(owner_id, plan.cache_disk);

        for (const Row &row : database.query("SELECT id, tick_rate FROM loops WHERE game_id = $1 AND running ORDER BY created_at", {*game[0]}))
        {
            if (++kept > plan.max_loops)
            {
                std::scoped_lock turn(turn_of(*row[0]));

                database.query("UPDATE loops SET running = false, last_error = 'the plan allows fewer loops' WHERE id = $1", {*row[0]});
                host().stop(*row[0]);
                continue;
            }

            if (auto instance = host().find(*row[0]))
            {
                instance->budget_ms = plan.loop_budget_ms;
            }
        }

        // A rate above the plan comes down, a running loop keeps working
        for (const Row &row : database.query("UPDATE loops SET tick_rate = $1 WHERE game_id = $2 AND tick_rate > $1 RETURNING id", {std::to_string(plan.max_tick_rate), *game[0]}))
        {
            host().set_rate(*row[0], plan.max_tick_rate);
        }
    }
}

/**
 * Stop every running loop of a game
 */
void ansekai::loops::stop_game(const std::string &game_id, const std::string &reason)
{
    // Rooms run code like loops, a stopped game ends them too
    ansekai::rooms::stop_game(game_id);

    ansekai::db::thread_connection().query("UPDATE loops SET running = false, last_error = $2 WHERE game_id = $1 AND running", {game_id, reason});
    host().stop_game(game_id);
}

/**
 * Stop every running loop of an account
 */
void ansekai::loops::stop_games_of(const std::string &owner_id)
{
    for (const Row &row : ansekai::db::thread_connection().query("SELECT id FROM games WHERE owner_id = $1", {owner_id}))
    {
        stop_game(*row[0]);
    }
}

/**
 * Get what the loops of a game do now
 */
ansekai::loops::Live ansekai::loops::live(const std::string &game_id)
{
    return host().live(game_id);
}

/**
 * Count the memory that running loops held since the last time
 */
void ansekai::loops::meter_memory()
{
    host().meter_memory();
}

/**
 * Write the waiting log lines
 */
void ansekai::loops::flush_logs(Database &database)
{
    auto lines = host().take_logs();

    if (lines.empty())
    {
        return;
    }

    bool kept = false;

    try
    {
        kept = ansekai::logs::write(database, "loop", lines);
    }
    catch (const std::exception &)
    {
        host().put_back_logs(std::move(lines));
        throw;
    }

    // ScyllaDB is away, the lines wait for the next flush, the waiting room has a size
    if (!kept)
    {
        host().put_back_logs(std::move(lines));
    }
}
