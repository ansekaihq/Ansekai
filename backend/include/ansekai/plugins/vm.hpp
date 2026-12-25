#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/players/players.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ansekai::plugins::history
{
    class History;
} // namespace ansekai::plugins::history

namespace ansekai::plugins::replica
{
    class Replica;
} // namespace ansekai::plugins::replica

namespace ansekai::worlds
{
    class RoomWorld;
} // namespace ansekai::worlds

namespace ansekai::plugins
{
    struct Handler
    {
        std::string kind; // rpc, hook or job
        std::string name;
        bool public_call = false;
        int every_seconds = 0;
    };

    struct Compiled
    {
        std::string bytecode;
        std::string error; // Empty when the code is good
    };

    struct Inspection
    {
        std::vector<Handler> handlers;
        std::string error; // Empty when the code is good
    };

    enum class Outcome
    {
        Done,
        Failed,      // The plugin called ansekai.fail, this is an answer and not a bug
        Crashed,     // An error in the code
        TimedOut,    // Too much time
        OutOfMemory  // Too much memory
    };

    struct Run
    {
        const players::GameAccess &access; // The module of the plugins, its game is the only one the code can touch
        const std::string &plugin;
        const std::string &bytecode;
        std::string kind;
        std::string name;
        nlohmann::json params;
        std::optional<std::string> player_id;
    };

    struct RunResult
    {
        Outcome outcome = Outcome::Crashed;
        nlohmann::json value;
        std::string code; // What ansekai.fail said
        std::string error; // What went wrong, only the owner of the game sees this
        std::vector<std::string> logs;
        int64_t micros = 0; // Time inside the code, the waits for the database don't count
        int64_t cpu_micros = 0; // Time the thread really ran, this is billed
        int64_t byte_seconds = 0; // The most memory of the run, held for as long as the run took
    };

    // How long a statement of a plugin run, and one of a step of a loop or a room, may take and wait for a row: the transaction around them takes these.
    // The last words of a player or a room, its leave and stop, come once and have longer
    db::Limits run_limits();
    db::Limits step_limits(const std::string &phase);

    // The same for the writes of a room on another server: the room had its answer already, so they wait as long as they can
    db::Limits write_limits();

    // One step of a loop
    struct Tick
    {
        std::string phase; // start, tick or stop, a room also has join, leave and message
        std::string player;  // Who joined, left or sent the message
        std::string message; // JSON, what a player sent to a room
        double seconds = 0; // Time since the last tick
        int64_t count = 0;
        int rate = 0;
        std::chrono::microseconds budget{0}; // Time this step can spend inside the code
        std::function<void()> before_data = nullptr; // Runs before the first call that reaches data, a step that never does costs no transaction
    };

    struct TickResult
    {
        Outcome outcome = Outcome::Crashed;
        std::string code;
        std::string error;
        std::vector<std::string> logs;
        int64_t micros = 0;
        int64_t cpu_micros = 0; // Time the thread really ran, this is billed
        bool waited_for_data = false; // It failed because the database was slow or away or another run held the data, that is no bug of the code
    };

    // What the code of a room reaches of its room, the rooms module gives this to the machine
    class RoomLink
    {
    public:
        virtual ~RoomLink() = default;

        virtual std::string room_id() const = 0;
        virtual std::string room_data() const = 0; // JSON that the room was opened with
        virtual std::vector<std::string> room_players() const = 0;

        // Send JSON to one player of the room or to all of them, false when the player isn't there
        virtual bool room_send(const std::string &player, const std::string &json) = 0;
        virtual void room_broadcast(const std::string &json) = 0;

        // Send a player out of the room, it can come back unless the code says no
        virtual bool room_kick(const std::string &player) = 0;

        // End the room after this step, the result goes to the record of the room
        virtual void room_close(const std::string &result_json) = 0;

        // The clock of the room in seconds since 1970, the SDK learns it from the pings of the room
        virtual double room_time() const = 0;

        // How long a message takes to a player and back in seconds, empty before its first ping came back
        virtual std::optional<double> room_ping(const std::string &player) const = 0;

        // The last second of the hit shapes, for shots that look back
        virtual history::History *room_history()
        {
            return nullptr;
        }

        // The state its players see, only what changed goes to them
        virtual replica::Replica *room_state()
        {
            return nullptr;
        }

        // The world the room opened with, empty for a template without one
        virtual worlds::RoomWorld *room_world()
        {
            return nullptr;
        }

        // The player that holds an object of the world now, empty while the server moves it
        virtual std::string room_object_holder(const std::string &)
        {
            return "";
        }

        // The code moves an object of the world, a player that holds it lets go first
        virtual void room_object_reclaim(std::size_t)
        {
        }

        // The synced objects of the room by id, of one owner or of all: {object, owner, prefab, key, position, rotation, velocity}, as the room
        // last accepted them
        virtual nlohmann::json room_synced(const std::optional<std::string> &)
        {
            return nlohmann::json::array();
        }

        // Let a player see every synced object of a room with an interest radius, false when the player isn't there
        virtual bool room_spectate(const std::string &, bool)
        {
            return false;
        }

        // A room on another server than its game reaches the data of the game through the home of the game
        virtual bool remote() const
        {
            return false;
        }

        // Run ansekai.<module>.<name> with the arguments on the home, the answer is {"n": count, "values": {"1": ...}} or {"error": text}
        // With later, a call that needs a trip gives a future instead, the code that made it waits for it while the room goes on
        struct HomeAnswer
        {
            nlohmann::json value;
            std::shared_future<nlohmann::json> later;
        };

        virtual HomeAnswer call_home(const std::string &, const std::string &, const nlohmann::json &, bool)
        {
            return {{{"error", "this room has no home to call"}}, {}};
        }
    };

    // A machine that stays between ticks, so the variables of the code are still there on the next one
    // It belongs to one thread at a time, but it can change threads between steps
    class LoopMachine
    {
    public:
        // Load the code and run its top, error() says if that failed
        // A room gives its link, the code of a room offers join, leave and message and needs no tick
        LoopMachine(players::GameAccess access, std::string name, const std::string &bytecode, RoomLink *room = nullptr);

        // Destructor
        ~LoopMachine();

        LoopMachine(const LoopMachine &) = delete;
        LoopMachine &operator=(const LoopMachine &) = delete;

        // Get what went wrong while loading, empty when the code is good
        const std::string &error() const;

        // Does the code offer this phase
        bool has(const std::string &phase) const;

        // Do handlers of a room wait for the home of its game
        bool waiting() const;

        // Run a step, a phase that the code doesn't offer does nothing but let the handlers that wait go on
        TickResult step(const Tick &tick);

        // Get the bytes that the machine holds now
        std::size_t memory() const;

    private:
        struct State;

        std::unique_ptr<State> state_;
    };

    // Turn source into bytecode, bytecode never comes from anywhere else because Luau doesn't check it
    Compiled compile(const std::string &source);

    // Run the top of the code to learn what it offers, it can't touch any data
    Inspection inspect(const std::string &name, const std::string &bytecode, const std::string &game_id, const std::string &account);

    // Run a handler in a fresh machine, nothing stays behind and nothing can reach another run
    RunResult run(const Run &request);
} // namespace ansekai::plugins
