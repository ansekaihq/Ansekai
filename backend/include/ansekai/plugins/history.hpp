#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct lua_State;

namespace ansekai::plugins
{
    class RoomLink;
} // namespace ansekai::plugins

// The last second of the hit shapes of a room, so a shot can be checked against where things were when the player saw them
// It keeps one frame for every tick, a room at 128 Hz keeps 129 of them
namespace ansekai::plugins::history
{
    inline constexpr int kMaxBodies = 128;         // In one frame
    inline constexpr int kMaxParts = 8;            // Of one body, like head and body
    inline constexpr int kMaxPartNames = 32;       // Different part names in one room
    inline constexpr double kKeptSeconds = 1.0;
    inline constexpr double kDefaultRewind = 0.5;  // How far back a shot of a player may go when the code doesn't say
    inline constexpr double kRewindSlack = 0.05;   // Above the ping and the delay, a shot comes a little late anyway
    inline constexpr double kDefaultDelay = 0.1;   // How far behind the SDK draws other players

    using Vector = std::array<float, 3>;

    enum class Kind : uint8_t
    {
        Sphere,
        Capsule,
        Box,
    };

    // A sphere has its center in a, a capsule goes from a to b, a box has its center in a and half of its size in b
    // A circle and a rect of a 2D game are a flat sphere and a flat box, z means nothing to them
    struct Shape
    {
        Kind kind = Kind::Sphere;
        uint8_t part = 0;
        bool flat = false;
        float radius = 0;
        Vector a{};
        Vector b{};
    };

    struct Hit
    {
        std::string id;
        std::string part;
        Vector point{};
        Vector normal{};
        float distance = 0;
    };

    struct Touch
    {
        std::string id;
        std::string part;
    };

    // One body of a frame, its shapes as they were then
    struct Pose
    {
        std::string id;
        std::vector<Shape> shapes;
    };

    class History
    {
    public:
        explicit History(int rate);

        // A new frame for the tick at this time, it starts with the bodies of the last one, the oldest frame goes when a second is full
        void begin(double time);

        // The shapes of a body in the frame of this tick, a second call for the same body replaces them, false when the frame is full
        bool record(const std::string &id, std::vector<Shape> shapes);

        // Leave a body out from this frame on, like a player who died or left
        void forget(const std::string &id);

        // The index of a part name, empty when the room has too many names
        std::optional<uint8_t> part_index(const std::string &name);
        const std::string &part_name(uint8_t index) const;

        // The times of the oldest and the newest frame, both 0 before the first frame
        double oldest() const;
        double newest() const;

        // Where every body was at a time, between two frames it is in between, outside the second it is the nearest frame
        std::vector<Pose> at(double time) const;

        // The nearest shape a ray touches at a time, the ignored bodies are skipped
        std::optional<Hit> raycast(double time, Vector origin, Vector direction, float distance, const std::vector<std::string> &ignore) const;

        // Every shape that a sphere touches at a time
        std::vector<Touch> overlap(double time, Vector center, float radius, const std::vector<std::string> &ignore) const;

        // The same two on the plane of x and y for 2D games, z of the ray and of every shape is left out
        std::optional<Hit> raycast2d(double time, Vector origin, Vector direction, float distance, const std::vector<std::string> &ignore) const;
        std::vector<Touch> overlap2d(double time, Vector center, float radius, const std::vector<std::string> &ignore) const;

        // What the frames hold, for the meter of the room
        std::size_t memory() const;

    private:
        struct Body
        {
            std::string id;
            uint16_t first = 0;
            uint8_t count = 0;
        };

        struct Frame
        {
            double time = 0;
            std::vector<Body> bodies;
            std::vector<Shape> shapes;
        };

        const Frame *frame_at(std::size_t age) const; // 0 is the newest
        std::optional<Hit> cast(double time, Vector origin, Vector direction, float distance, const std::vector<std::string> &ignore, bool plane) const;
        std::vector<Touch> touch(double time, Vector center, float radius, const std::vector<std::string> &ignore, bool plane) const;

        std::vector<Frame> frames_;
        std::size_t next_ = 0;  // Where the next frame goes
        std::size_t count_ = 0; // Frames with a time
        std::vector<std::string> part_names_;
    };

    // Push the ansekai.history table for the code of a room, a shot of a player is held to the ping the room measured for it
    void open(lua_State *state, RoomLink &room);
} // namespace ansekai::plugins::history
