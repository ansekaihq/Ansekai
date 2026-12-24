#pragma once

#include "ansekai/worlds/shapes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The Jolt system of a room that opened with a world: the still bodies of the world, and the objects that move in it (docs/worlds.md)
namespace ansekai::worlds
{
    // A shape that a cast moves, like the shape of a player
    struct CastShape
    {
        enum class Kind
        {
            Box,
            Sphere,
            Capsule // Along y
        };

        Kind kind = Kind::Sphere;
        std::array<float, 3> half_extents{0.5f, 0.5f, 0.5f};
        float radius = 0.5f;
        float half_height = 0.5f;
    };

    // What a ray or a cast hit first
    struct Hit
    {
        std::array<float, 3> point{0, 0, 0};
        std::array<float, 3> normal{0, 0, 0};
        float fraction = 0;
        float depth = 0; // How far a shape that starts inside something is in it
    };

    // Where an object that moves is now
    struct ObjectState
    {
        std::array<float, 3> position{0, 0, 0};
        std::array<float, 4> rotation{0, 0, 0, 1};
        std::array<float, 3> velocity{0, 0, 0};
        bool asleep = false;
    };

    class RoomWorld
    {
    public:
        // The system of a room with the bodies of the world, its memory counts for the room
        explicit RoomWorld(std::shared_ptr<const Built> world);

        // Destructor
        ~RoomWorld();

        RoomWorld(const RoomWorld &) = delete;
        RoomWorld &operator=(const RoomWorld &) = delete;

        // The first thing a ray from one point to another hits
        std::optional<Hit> raycast(std::array<float, 3> from, std::array<float, 3> to) const;

        // The first thing a shape moved from one place to another hits, turned by a quaternion of x, y, z and w
        // With walls, only the still bodies of the world and those objects count: the check of a move doesn't hit a ball, nor a door that moved
        // a moment ago and stood elsewhere on the screen of the player
        std::optional<Hit> cast(const CastShape &shape, std::array<float, 3> from, std::array<float, 3> to, std::array<float, 4> rotation = {0, 0, 0, 1},
                                const std::vector<std::size_t> *walls = nullptr) const;

        // The same with the shape of an object of the world, for the moves of one a player holds
        std::optional<Hit> cast_object(std::size_t index, std::array<float, 3> from, std::array<float, 3> to, std::array<float, 4> rotation,
                                       const std::vector<std::size_t> &walls) const;

        // The objects of players whose bodies are this close to an object of the world, they touch it
        std::vector<uint32_t> touching(std::size_t index, float margin) const;

        // A player holds an object: it is kinematic and goes where the room accepted its moves; let go, it is dynamic again at that speed
        void hold(std::size_t index, std::array<float, 3> position, std::array<float, 4> rotation);
        void let_go(std::size_t index, std::array<float, 3> velocity);

        // The objects of the world that move, in the order of its file
        std::size_t objects() const;
        const std::string &key(std::size_t index) const;
        bool kinematic(std::size_t index) const;
        std::optional<std::size_t> find(const std::string &key) const;

        ObjectState state(std::size_t index) const;

        // Put an object somewhere at once, it wakes up
        void place(std::size_t index, std::array<float, 3> position, std::array<float, 4> rotation);
        void set_velocity(std::size_t index, std::array<float, 3> velocity);

        // Kick a dynamic object
        void add_impulse(std::size_t index, std::array<float, 3> impulse);

        // A kinematic object goes there in that time and pushes what is in the way, like a door or a lift
        void move_to(std::size_t index, std::array<float, 3> position, std::array<float, 4> rotation, double seconds);

        // The object of a player as a kinematic body: it goes where the room accepted it with the next step and pushes what it walks into
        void put_player(uint32_t object, const CastShape &shape, std::array<float, 3> position, std::array<float, 4> rotation);
        void drop_player(uint32_t object);

        // Move time on, the objects fall and push
        void step(double seconds);

        // The last step ran out of time, some things that touch went through each other
        bool late() const;

        // Bytes of the system of this room, without the shapes of the world that the rooms of the server share
        std::size_t memory() const;

    private:
        struct State;
        std::unique_ptr<State> state_;
    };
} // namespace ansekai::worlds
