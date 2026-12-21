#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

struct lua_State;

namespace ansekai::plugins
{
    class RoomLink;
} // namespace ansekai::plugins

namespace ansekai::plugins::physics
{
    inline constexpr int kMaxWorlds = 4;          // In one machine, 2D and 3D together
    inline constexpr int kGameWorlds2D = 256;     // 2D worlds of one game in the process: Box2D has 1024 for all of them, one game can't take them all
    inline constexpr int kMaxBodies = 4096;       // In one world, a world asks for less with maxBodies
    inline constexpr int kDefaultBodies = 1024;
    inline constexpr double kMaxStepSeconds = 0.25; // A longer step is cut, so one call can't hold the thread
    inline constexpr int kMaxCollisionSteps = 4;

    // What one machine gives physics, it lives as long as the machine
    struct Host
    {
        const std::size_t *lua_memory = nullptr; // What Luau holds now
        const std::size_t *max_memory = nullptr; // For Luau and physics together
        std::atomic<int64_t> bytes{0};           // What Jolt and Box2D hold for this machine
        int worlds = 0;
        std::string game; // Whose machine it is, its 2D worlds count for that game
    };

    // Set up Jolt once for the process, its memory goes through allocate()
    void start();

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
