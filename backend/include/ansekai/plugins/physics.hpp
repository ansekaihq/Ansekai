#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

struct lua_State;

namespace JPH
{
    class PhysicsSystem;
} // namespace JPH

namespace ansekai::plugins
{
    class RoomLink;
} // namespace ansekai::plugins

namespace ansekai::plugins::physics
{
    inline constexpr int kMaxWorlds = 4;          // In one machine, 2D and 3D together
    inline constexpr int kGameWorlds2D = 256;     // 2D worlds of one game in the process: Box2D has 4096 for all of them, one game can't take them all
    inline constexpr int kMaxBodies = 4096;       // In one world, a world asks for less with maxBodies
    inline constexpr int kDefaultBodies = 1024;
    inline constexpr double kMaxStepSeconds = 0.25; // A longer step is cut, so one call can't hold the thread
    inline constexpr int kMaxCollisionSteps = 4;

    // What one machine gives physics, it lives as long as the machine
    struct Host
    {
        const std::size_t *lua_memory = nullptr; // What Luau holds now
        const std::size_t *max_memory = nullptr; // For Luau and physics together
        const std::chrono::steady_clock::time_point *code_end = nullptr; // When the time of the code that runs now is over, the first of the two counts
        const std::chrono::steady_clock::time_point *run_end = nullptr;
        std::atomic<int64_t> bytes{0};           // What Jolt and Box2D hold for this machine
        int worlds = 0;
        std::string game; // Whose machine it is, its 2D worlds count for that game

        std::chrono::steady_clock::time_point deadline() const
        {
            return std::min(*code_end, *run_end);
        }
    };

    // Set up Jolt once for the process, its memory goes through allocate()
    void start();

    // Jolt finds what touches what through a tree with a fixed number of nodes, and ends the process when there is none left. A body that joins alone
    // makes the tree deeper, and the nodes of bodies that left only come back when the tree is built again. So a system gets nodes for more bodies than
    // it may hold, and its tree is built again after some joined. Whoever makes a system keeps the number of its bodies below what it asked for
    class Tree
    {
    public:
        // The number of bodies to make a system with, when it may hold this many
        static constexpr unsigned room_for(unsigned bodies)
        {
            return bodies * 2 + 256;
        }

        // A body joined the system
        void joined(JPH::PhysicsSystem &system);

    private:
        int joined_ = 0;
    };

    // Push the ansekai.physics table of Jolt, every world it makes counts against the host
    void open(lua_State *state, Host &host);

    // Push the table of ansekai.room.world: raycast and castShape against the world the room opened with, each call asks the room for it
    void open_room_world(lua_State *state, RoomLink &room);

    // Push the table of ansekai.room.sync: where the synced objects of the room are, as the room last accepted them
    void open_room_sync(lua_State *state, RoomLink &room);

    // Push the ansekai.physics2d table of Box2D, the same host counts its worlds too
    void open_2d(lua_State *state, Host &host);

    // Memory of both engines passes through here, every block remembers the machine that paid for it
    void *allocate(std::size_t size, std::size_t alignment);
    void release(void *block);

    // The machine that pays for the blocks made on this thread while it lives
    class Paying
    {
    public:
        explicit Paying(Host &host);

        // Destructor
        ~Paying();

        Paying(const Paying &) = delete;
        Paying &operator=(const Paying &) = delete;

    private:
        Host *before_;
    };
} // namespace ansekai::plugins::physics
