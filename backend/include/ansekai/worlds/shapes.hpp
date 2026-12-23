#pragma once

#include "ansekai/worlds/worlds.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace JPH
{
    class PhysicsSystem;
} // namespace JPH

// The Jolt shapes of a world: made once on a server, shared by every room that opens with it (docs/worlds.md)
namespace ansekai::worlds
{
    inline constexpr std::size_t kMaxShapeMemory = 256ull * 1024 * 1024; // What the shapes of one version may take, more is refused at the upload, and those of a game on one server
    inline constexpr std::size_t kMaxTotalShapes = 4ull * 1024 * 1024 * 1024; // Of every game on a server, a quarter of a machine with less than 16 GB
    inline constexpr std::size_t kKeptBuilt = 8;                         // Versions kept made while no room holds them
    inline constexpr int kBuildsAtOnce = 2;                              // Threads that make shapes, the rest of the server goes on

    // The shapes of a version, Jolt never changes a shape once it is made, so rooms on many threads read them at once
    struct Built;

    // Make the shapes of a checked world, the error says why Jolt can't, like a convex hull of points on one plane
    std::expected<std::shared_ptr<const Built>, std::string> build(const World &world);

    // Where the bytes of a file come from when this server doesn't keep it, a room of another home fetches them from there
    using Fetch = std::function<std::optional<std::string>()>;

    // The shapes of a version of a game on this server: made from its file once while something holds them or they were used lately
    // Without a fetch the file is read from the store of this server
    std::expected<std::shared_ptr<const Built>, std::string> shared(const std::string &game_id, const std::string &hash, const Fetch &fetch = {});

    // Bytes the shapes take
    std::size_t memory(const Built &built);

    // Bodies that adding the world to a system makes
    std::size_t body_count(const Built &built);

    // Add the world to a system as still bodies on this object layer
    void add_bodies(JPH::PhysicsSystem &system, const Built &built, uint16_t layer);

    // An object of the world that moves, as a room knows it
    struct MovingObject
    {
        std::string key;
        std::string name;
        Motion motion = Motion::Dynamic;
    };

    // The objects of the world that move, in the order of the file
    const std::vector<MovingObject> &moving_objects(const Built &built);

    // Add them to a system on this object layer, awake: the ids of their bodies, in the order of the file, as Jolt writes a BodyID in 32 bits
    std::vector<uint32_t> add_objects(JPH::PhysicsSystem &system, const Built &built, uint16_t layer);

    // Bytes the shapes of every world on this server take now
    int64_t total_memory();
} // namespace ansekai::worlds
