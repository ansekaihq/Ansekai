#pragma once

#include "ansekai/worlds/shapes.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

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
        std::optional<Hit> cast(const CastShape &shape, std::array<float, 3> from, std::array<float, 3> to, std::array<float, 4> rotation = {0, 0, 0, 1}) const;

        // Bytes of the system of this room, without the shapes of the world that the rooms of the server share
        std::size_t memory() const;

    private:
        struct State;
        std::unique_ptr<State> state_;
    };
} // namespace ansekai::worlds
