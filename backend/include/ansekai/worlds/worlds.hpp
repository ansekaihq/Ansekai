#pragma once

#include "ansekai/http/router.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

// Worlds: the still collision of a level in one file, a room template names one and its rooms open with it (docs/worlds.md)
namespace ansekai::worlds
{
    inline constexpr std::size_t kMaxFileSize = 32 * 1024 * 1024;
    inline constexpr std::size_t kMaxBodies = 16384;
    inline constexpr std::size_t kMaxObjects = 256; // Moving objects of a world, they count toward the synced objects of a room
    inline constexpr std::size_t kMaxKeySize = 64;
    // Of all bodies together: many bodies may name the same part of the data, each still costs its own work and memory
    inline constexpr uint64_t kMaxTriangles = 2'000'000;
    inline constexpr uint64_t kMaxVertices = 3 * kMaxTriangles;
    inline constexpr uint64_t kMaxHullPoints = 1'000'000;
    inline constexpr uint64_t kMaxSamples = 4ull * 2049 * 2049;
    inline constexpr std::size_t kMaxConvexPoints = 256;    // Of one body
    inline constexpr uint32_t kMaxHeightfieldSize = 2049;   // Of one body, on a side
    inline constexpr int kMaxWorlds = 20;    // Of a game
    inline constexpr int kKeptVersions = 30; // Of a world, besides those a version of a template names
    inline constexpr int64_t kMaxGameBytes = 512ll * 1024 * 1024;

    enum class ShapeType
    {
        Box,
        Sphere,
        Capsule,  // Along y
        Cylinder, // Along y
        Convex,
        Mesh,
        Heightfield
    };

    // A part of the data: its offset in bytes from the start of the data and how many values it has
    struct Part
    {
        uint64_t offset = 0;
        uint64_t count = 0;
    };

    struct Body
    {
        std::string name;
        std::array<float, 3> position{0, 0, 0};
        std::array<float, 4> rotation{0, 0, 0, 1}; // x, y, z, w
        float friction = 0.6f;
        float restitution = 0;
        ShapeType type = ShapeType::Box;
        std::array<float, 3> half_extents{0, 0, 0};
        float radius = 0;
        float half_height = 0;
        Part points;   // Convex: xyz of float32
        Part vertices; // Mesh: xyz of float32
        Part indices;  // Mesh: three uint32 for each triangle
        Part samples;  // Heightfield: size x size heights of float32
        uint32_t size = 0;
        std::array<float, 3> scale{1, 1, 1}; // Heightfield: a step in x, y and z
    };

    enum class Motion
    {
        Dynamic,  // Falls and gets pushed
        Kinematic // Moves only where the code of the room sends it, like a door or a lift
    };

    // An object of the level that moves, the server moves it in the system of each room (part 2 of docs/worlds.md)
    struct WorldObject
    {
        std::string key; // The id the editor gave it, a client finds its object by it
        Body body;       // Its shape and where it starts, a box, sphere, capsule, cylinder or convex
        Motion motion = Motion::Dynamic;
        float mass = 1;
    };

    // A file that passed every check
    struct World
    {
        std::vector<Body> bodies;
        std::vector<WorldObject> objects;
        std::string data; // The binary part, the bodies name pieces of it
        nlohmann::json source = nlohmann::json::object();
        uint64_t triangles = 0;
    };

    // Read and check a file, the error says what is wrong with it
    std::expected<World, std::string> parse(std::string_view file);

    // Make the file of a world
    std::string write(const World &world);

    // The name of the file of a version in Kura
    std::string object_name(const std::string &game_id, const std::string &hash);

    // The routes of the panel, the upload with its ticket and the file for a member that runs a room
    void add_routes(http::Router &router);
} // namespace ansekai::worlds
