#pragma once

#include "ansekai/worlds/room_world.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Objects of a room that every client sees the same, the server checks each move of a player against the world of the room (docs/worlds.md)
// One room has one, only the job that holds the room touches it, under the lock of the room
namespace ansekai::rooms
{
    inline constexpr int kMaxObjectsOfPlayer = 8;
    inline constexpr int kMaxObjects = 256;          // Of a room, the system of its world has room for these
    inline constexpr int kMovesInStep = 8;           // Of one object in one step, a flood waits for the next one
    inline constexpr int kMaxPrefabs = 64;           // Whose rules a template has
    inline constexpr double kSpawnsAtOnce = 2 * kMaxObjectsOfPlayer; // A player makes so many objects at once,
    inline constexpr double kSpawnsInSecond = 2;                     // and then so many a second
    inline constexpr double kRelocateAfter = 5;      // Seconds before a player may make an object far from its others and its last place again, like after a death;
                                                     // the first ones, as many as it has at most, are free
    inline constexpr float kNearOwn = 5.0f;          // Meters from an object of the player that count as near it, like a crate it throws. The way
                                                     // there is one like any other: it takes time and no wall may be in it
    inline constexpr std::size_t kMaxSources = 4;    // Places a new object may have come from, one free way is enough
    inline constexpr double kTimeAhead = 0.25;       // Seconds of movement a client may be ahead once, the jitter of a network
    inline constexpr double kTimeSaved = 2.0;        // The most it saves up while nothing of it arrives, a hiccup of the network and no more
    inline constexpr std::size_t kMaxSnapshotSize = 1000; // Fits a datagram of WebTransport
    inline constexpr float kTouchMargin = 0.1f;         // A body of a player this close to an object of the world touches it
    inline constexpr double kHoldSeconds = 1.0;         // A player holds an object of the world this long after its last touch
    inline constexpr double kTakeAfter = 0.25;          // Another player takes it when the holder didn't touch it this long
    inline constexpr float kTakeBelow = 2.0f;           // And it goes slower than this, in meters a second
    inline constexpr float kHeldSpeed = 30;             // A held object goes this fast at most, a ball thrown at a goal is fast but no jump
    inline constexpr double kSettled = 0.2;             // A door that stood still for the round trip of a player and this long is a wall to it
    inline constexpr double kWallRtt = 0.3;             // The longest round trip a closing door waits for, by the lowest one the player had
    inline constexpr double kAirMost = 2.0;             // A player holds an object of the world up in the air with nothing under it this long at most, a ball glued to a body falls
    inline constexpr double kHoldRest = 1.0;            // Then that player can't take it again for this long
    inline constexpr float kGravity = 9.81f;            // A held object that touches nothing falls at least like this after the last touch
    inline constexpr float kFloatSlack = 0.3f;          // Meters above its fall a held object may be
    inline constexpr float kKickUp = 10;                // Meters a second up a touch gives at most, more is no kick
    inline constexpr float kPullNear = 0.5f;            // A body of the holder this close to a held object pulls it when the object comes toward it
    inline constexpr float kPullMost = 1.0f;            // Meters a held object may come toward the body of its holder, a body only pushes, more is a ball glued to the feet
    inline constexpr float kPullFade = 0.5f;            // Meters a second the pull fades, a ball that rolls back into its player is no glue

    // A move of an object of a player, from the binary packet 0x85
    struct Move
    {
        uint32_t object = 0;
        uint32_t epoch = 0; // The corrections the client took, a move of an older one came from a refused place
        uint64_t seq = 0;
        double time = 0; // The clock of the room when the client made it
        std::array<float, 3> position{0, 0, 0};
        std::array<float, 4> rotation{0, 0, 0, 1};
        std::array<float, 3> velocity{0, 0, 0};
        double came = 0; // When it reached the server
    };

    // A move that broke the rules, for the code of the room, its log and the kick
    struct Report
    {
        std::string player;
        uint32_t object = 0;
        std::string kind; // speed, teleport, wall, inside
        double by = 0;    // How far past the limit, in meters
        double suspicion = 0;
    };

    // What the room checks an object of a player with. It comes from the template of the room by the name of the prefab, a client only names the prefab
    struct Prefab
    {
        worlds::CastShape shape{.kind = worlds::CastShape::Kind::Capsule, .half_extents = {0.5f, 0.5f, 0.5f}, .radius = 0.4f, .half_height = 0.5f};
        std::array<float, 3> center{0, 0, 0}; // Of the shape, from the place of the object
        float max_speed = 10;                 // Meters a second
        float step = 0.3f;                    // Stairs as high as this are no wall
        float skin = 0.08f;                   // Touching a wall this close is no hit
    };

    // Read the prefabs of a template: [{"prefab", "shape": {"kind", "radius", "height", "size"}, "center", "maxSpeed", "step", "skin"}],
    // empty when one of them can't be
    std::optional<std::map<std::string, Prefab>> read_prefabs(const nlohmann::json &list);

    // What a step leaves to send
    struct SyncOutput
    {
        std::vector<std::pair<std::string, nlohmann::json>> owner_events; // To one player: corrections
        std::vector<nlohmann::json> spawned;                              // To everyone
        std::vector<uint32_t> despawned;
        std::vector<nlohmann::json> authority; // To everyone: who holds an object of the world now
        std::vector<Report> reports;
    };

    // What one player gets in a step: the objects that came into its view, those that went out of it, and the packets of the snapshot
    struct View
    {
        std::vector<nlohmann::json> spawned;
        std::vector<uint32_t> despawned;
        std::vector<std::string> packets;
    };

    class Sync
    {
    public:
        // A player gets only the objects this close to one of its own, 0 sends every object to everyone. A player whose objects went sees what is
        // around the last place, one that never had an object sees nothing
        void set_interest(float radius);

        // The code of the room lets a player see every object, like someone who only watches
        void spectate(const std::string &player, bool on);

        // What the template says about each prefab. One that names some names them all, players can't make another. Of a template that names none the
        // room knows neither the shapes nor their places: only the speed is checked, with the one a Prefab has by default
        void set_prefabs(std::map<std::string, Prefab> prefabs);

        // The prefabs that were made since the last call and the template doesn't name, each once
        std::vector<std::string> take_unknown();

        // Whether the template names prefabs, then players make no others
        bool names_prefabs() const
        {
            return !prefabs_.empty();
        }

        // What a player gets after a step: greeted is a player that just said hello and gets everything it sees, full a snapshot of all of it
        View view(const std::string &viewer, bool greeted, const SyncOutput &output, double now, bool full);

        // A player makes an object it moves, the number of the object comes back at once and the others hear of it with the next step
        // The template decides about its shape and its speed. It can't start far from where the last one went too often, that is no way to jump
        std::expected<uint32_t, std::string> spawn(const std::string &player, const nlohmann::json &data, double now);

        // A player takes away one of its objects
        bool despawn(const std::string &player, uint32_t object, double now);

        // A player left, its objects go with it
        void forget(const std::string &player, double now);

        // A move came, it waits for the next step
        void move(const std::string &player, const Move &move);

        // The objects of the world that move become objects of the server, once when the room opens
        void add_world(const worlds::RoomWorld &world);

        // Check the moves that came against the world, with the clock of the room and the round trips of the players, then step the world by
        // seconds: the objects of the players push, those of the server fall and roll
        // The lowest round trip of each player decides when a door that moved is a wall to it, a ping made high on purpose buys no time
        SyncOutput step(worlds::RoomWorld *world, double now, double seconds, const std::map<std::string, double> &pings, const std::map<std::string, double> &lowest);

        // The code of the room moves an object of the world: a player that holds it lets go at once, the code wins
        void reclaim(std::size_t index, worlds::RoomWorld &world);

        // Whether a player hears of this object: one near it with an interest, or the one that held it until this step
        bool sees(const std::string &viewer, uint32_t object) const;

        // The objects a player sees, for sync.list
        std::vector<nlohmann::json> everything(const std::string &viewer) const;

        // Every object with where the room last accepted it, or those of one owner, by id: what the code of the room reads
        nlohmann::json listing(const std::optional<std::string> &owner) const;

        // The snapshots of every player went out, nothing counts as changed anymore
        void sent();

        // How much the moves of a player broke the rules lately, 0 to 1
        double suspicion(const std::string &player, double now) const;

        // The player that holds an object of the world, empty while the server moves it or there is none of that key
        std::string holder(const std::string &key) const;

        // Nothing to check or send: no objects, and the last one went long enough ago that every client knows, a full snapshot with nothing in it
        // tells a client that missed its despawn
        bool idle(double now) const;

    private:
        // A place a new object may have come from, and what its time would be then
        struct Source
        {
            std::array<float, 3> place{0, 0, 0};
            double passed = 0;
        };

        struct Object
        {
            uint32_t id = 0;
            std::string owner; // Empty for an object of the server
            std::string key;   // Of an object of the world, the id its editor gave it
            std::size_t index = 0; // Of an object of the world in the system of the room
            bool server = false;
            bool kinematic = false;   // An object of the world that only the code moves, like a door
            double touched_at = 0;    // The last touch of its holder
            double air_since = 0;     // When its holder lifted it off anything still, 0 while something holds it up
            std::string last_holder;  // The one before, it hears that it let go
            std::string rest_player;  // Held too long, it can't take it again until rest_until
            double rest_until = 0;
            std::array<float, 3> lift_from{0, 0, 0}; // Where it was at the last touch and how fast it went up, it falls from there
            float lift_speed = 0;
            double lift_at = 0;
            float pull = 0;                          // Meters it came toward a body of its holder, it fades
            std::array<float, 3> pull_from{0, 0, 0}; // Where it was at the step before
            double moved_at = 0;      // When it last moved, a door that just moved is no wall yet
            std::string prefab;
            nlohmann::json data;
            Prefab rules;
            bool ruled = false;          // The template names its prefab, without that no wall is checked
            double made_at = 0;          // When the player made it or got hold of it, its time runs from there
            std::vector<Source> from;    // Made near these places, the ways from there are checked with the next step. Until then nothing starts from it
            std::array<float, 3> position{0, 0, 0};
            std::array<float, 4> rotation{0, 0, 0, 1};
            std::array<float, 3> velocity{0, 0, 0};
            std::array<float, 3> step_from{0, 0, 0}; // Where it was at the step before, how fast a held object really goes
            float went = 0;                          // Meters a second between the last two steps
            double time = 0;  // Of the last checked move, the clock of the room
            double came = 0;  // When that move reached the server
            double claimed = 0; // Seconds of movement its client says it had and didn't use, and those that really went by. A move needs both,
            double passed = 0;  // and one that takes more than there is goes back
            uint64_t seq = 0;
            uint32_t epoch = 0;
            nlohmann::json correction; // The last one, sent again while moves of an older epoch keep coming: it got lost on the way
            double corrected_at = 0;
            bool changed = true; // Since the last snapshot
            std::deque<Move> waiting;
        };

        // The objects a player made lately, and where the last one that went was
        struct Maker
        {
            double spawns = kSpawnsAtOnce;
            double at = 0;
            std::optional<std::array<float, 3>> last;
            double gone_at = 0;
            double passed = 0; // What the last object had left of its time, one made in its place goes on with it
            double relocations = kMaxObjectsOfPlayer;
        };

        struct Suspicion
        {
            double score = 0;
            double at = 0;
        };

        nlohmann::json spawned_json(const Object &object) const;
        std::set<uint32_t> visible(const std::string &viewer) const;

        // The packets of what changed for one player among what it sees, its own objects aren't in them; full sends all it sees, entering
        // objects go even when they didn't move, the player just started seeing them
        std::vector<std::string> snapshot(const std::string &viewer, double now, bool full, const std::set<uint32_t> &shown, const std::set<uint32_t> &entering) const;
        std::optional<Report> check(Object &object, const Move &move, const worlds::RoomWorld *world, double rtt, double wall_rtt, double now) const;
        std::optional<Report> check_speed(Object &object, const Move &move, float went) const;
        void remember_place(Object &object, double now);
        static double time_left(Object &object, double now);
        void arrive(Object &object, const worlds::RoomWorld *world, double now, SyncOutput &output);
        std::optional<Report> check_way(const Object &object, const std::array<float, 3> &from, const std::array<float, 3> &to, const std::array<float, 4> &rotation,
                                        const worlds::RoomWorld &world, double wall_rtt, double now) const;
        void refuse(Object &object, uint64_t seq, double now, SyncOutput &output);
        std::vector<std::size_t> walls(double rtt, double now) const;
        void give(Object &object, const std::string &player, double now, SyncOutput &output, worlds::RoomWorld &world);
        void take_back(Object &object, SyncOutput &output, worlds::RoomWorld &world);
        nlohmann::json authority_json(const Object &object) const;
        void blame(Report &report, double weight, double now);

        std::map<uint32_t, Object> objects_;
        std::map<std::string, Prefab> prefabs_;
        std::set<std::string> unknown_;      // Prefabs without rules the room heard of
        std::vector<std::string> unknown_new_;
        std::map<std::string, Maker> makers_;
        std::set<std::string> spectators_;
        std::map<std::string, Suspicion> suspicion_;
        std::vector<uint32_t> spawned_; // Made since the last step, nobody heard of them yet
        std::vector<uint32_t> despawned_;
        std::vector<uint32_t> released_; // Objects of the world whose holder left, the next step gives them back to the server
        std::vector<nlohmann::json> reclaimed_; // Who holds what after the code took objects back, the next step tells it
        float interest_ = 0;
        std::map<std::string, std::set<uint32_t>> seen_; // What each player saw after the last step
        uint32_t next_ = 1;
        double emptied_at_ = 0; // When the last object went
    };
} // namespace ansekai::rooms
