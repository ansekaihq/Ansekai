#include "ansekai/rooms/sync.hpp"

#include "ansekai/data/data.hpp"
#include "ansekai/plugins/replica.hpp"
#include "ansekai/wire/wire.hpp"

#include <algorithm>
#include <cmath>

/**
 * Usings
 */
using ansekai::rooms::Move;
using ansekai::rooms::Report;
using ansekai::rooms::Sync;
using ansekai::rooms::SyncOutput;
using ansekai::rooms::View;
using ansekai::worlds::CastShape;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr double kCorrectAgain = 0.5;        // Seconds before a correction goes again to a client that still moves from the refused place
constexpr double kFarewellSeconds = 5;       // Full snapshots go on this long after the last object went, its despawn may have been lost
constexpr float kDistanceSlack = 0.25f;      // Meters an object may be past its speed, floats and the step of a client; what it takes is paid back
constexpr float kSpeedSlack = 1.1f;          // And ten percent of its speed
constexpr float kTeleport = 3.0f;            // A move this many times past its limit is a jump
constexpr double kFadeSeconds = 30;          // Suspicion halves a bit faster than this, a player who stopped breaking rules is clean again soon
constexpr std::size_t kMaxPrefab = 128;
constexpr std::size_t kMaxData = 1024;
constexpr float kMaxSize = 20;
constexpr float kMaxSpeed = 1000;
constexpr std::size_t kMaxMakers = 2000;     // Players whose last place is kept, more than a room has
constexpr std::size_t kMaxUnknown = 64;      // Prefabs without rules the developer hears of, the names come from clients
constexpr float kMaxCoordinate = 100000;

namespace
{
    std::array<float, 3> plus(const std::array<float, 3> &first, const std::array<float, 3> &second)
    {
        return {first[0] + second[0], first[1] + second[1], first[2] + second[2]};
    }

    float distance(const std::array<float, 3> &first, const std::array<float, 3> &second)
    {
        float x = first[0] - second[0];
        float y = first[1] - second[1];
        float z = first[2] - second[2];

        return std::sqrt(x * x + y * y + z * z);
    }

    std::optional<float> number(const json &data, const char *name, float low, float high, float fallback)
    {
        auto field = data.find(name);

        if (field == data.end())
        {
            return fallback;
        }

        if (!field->is_number() || !std::isfinite(field->get<double>()) || field->get<double>() < low || field->get<double>() > high)
        {
            return std::nullopt;
        }

        return field->get<float>();
    }

    template <std::size_t Count>
    std::optional<std::array<float, Count>> numbers(const json &data, const char *name, float limit, std::array<float, Count> fallback)
    {
        auto field = data.find(name);

        if (field == data.end())
        {
            return fallback;
        }

        if (!field->is_array() || field->size() != Count)
        {
            return std::nullopt;
        }

        std::array<float, Count> values{};

        for (std::size_t index = 0; index < Count; index++)
        {
            const json &item = (*field)[index];

            if (!item.is_number() || !std::isfinite(item.get<double>()) || std::fabs(item.get<double>()) > limit)
            {
                return std::nullopt;
            }

            values[index] = item.get<float>();
        }

        return values;
    }

    // The shape the server checks moves with: smaller by the skin, so touching a wall is no hit, and lifted by the step, so stairs aren't either
    CastShape checked_shape(const CastShape &shape, float skin, float step, float &lift)
    {
        CastShape checked = shape;

        lift = 0;

        switch (shape.kind)
        {
        case CastShape::Kind::Capsule:
            lift = std::min(step, shape.half_height * 2) / 2;
            checked.radius = std::max(shape.radius - skin, 0.01f);
            checked.half_height = std::max(shape.half_height - lift, 0.0f);
            break;
        case CastShape::Kind::Box:
            lift = std::min(step, shape.half_extents[1]) / 2;
            checked.half_extents = {std::max(shape.half_extents[0] - skin, 0.01f), std::max(shape.half_extents[1] - lift - skin, 0.01f),
                                    std::max(shape.half_extents[2] - skin, 0.01f)};
            break;
        case CastShape::Kind::Sphere:
            checked.radius = std::max(shape.radius - skin, 0.01f);
            break;
        }

        return checked;
    }

    // A velocity no longer than this
    std::array<float, 3> slower(const std::array<float, 3> &velocity, float most)
    {
        float speed = distance(velocity, {0, 0, 0});

        return speed <= most ? velocity : std::array<float, 3>{velocity[0] * most / speed, velocity[1] * most / speed, velocity[2] * most / speed};
    }

    json vector_json(const std::array<float, 3> &value)
    {
        return json::array({value[0], value[1], value[2]});
    }
} // namespace

/**
 * Read the prefabs of a template
 */
std::optional<std::map<std::string, ansekai::rooms::Prefab>> ansekai::rooms::read_prefabs(const json &list)
{
    std::map<std::string, Prefab> prefabs;

    if (!list.is_array() || list.size() > static_cast<std::size_t>(kMaxPrefabs))
    {
        return std::nullopt;
    }

    for (const json &item : list)
    {
        if (!item.is_object() || !item.contains("prefab") || !item["prefab"].is_string())
        {
            return std::nullopt;
        }

        Prefab prefab;
        std::string name = item["prefab"].get<std::string>();
        const json &shape = item.contains("shape") && item["shape"].is_object() ? item["shape"] : json::object();
        std::string kind = shape.contains("kind") && shape["kind"].is_string() ? shape["kind"].get<std::string>() : "capsule";
        auto radius = number(shape, "radius", 0.01f, kMaxSize, prefab.shape.radius);
        auto height = number(shape, "height", 0, kMaxSize, prefab.shape.half_height * 2);
        auto size = numbers<3>(shape, "size", kMaxSize, {1, 1, 1});
        auto center = numbers<3>(item, "center", kMaxSize, prefab.center);
        auto speed = number(item, "maxSpeed", 0.1f, kMaxSpeed, prefab.max_speed);
        auto step = number(item, "step", 0, 2, prefab.step);
        auto skin = number(item, "skin", 0, 0.5f, prefab.skin);

        if (name.empty() || name.size() > kMaxPrefab || !radius || !height || !size || !center || !speed || !step || !skin || (kind != "capsule" && kind != "sphere" && kind != "box") ||
            std::ranges::any_of(*size, [](float value) { return value < 0.01f; }))
        {
            return std::nullopt;
        }

        prefab.shape.kind = kind == "sphere" ? CastShape::Kind::Sphere : kind == "box" ? CastShape::Kind::Box : CastShape::Kind::Capsule;
        prefab.shape.radius = *radius;
        prefab.shape.half_height = *height / 2;
        prefab.shape.half_extents = {(*size)[0] / 2, (*size)[1] / 2, (*size)[2] / 2};
        prefab.center = *center;
        prefab.max_speed = *speed;
        prefab.step = *step;
        prefab.skin = *skin;

        // The same name twice, nobody could say which one counts
        if (!prefabs.emplace(std::move(name), prefab).second)
        {
            return std::nullopt;
        }
    }

    return prefabs;
}

/**
 * What the template says about each prefab
 */
void Sync::set_prefabs(std::map<std::string, Prefab> prefabs)
{
    prefabs_ = std::move(prefabs);
}

/**
 * The prefabs the template doesn't name
 */
std::vector<std::string> Sync::take_unknown()
{
    return std::exchange(unknown_new_, {});
}

/**
 * The time an object has for its way now, what went by since its last move or since it was made is in it once
 */
double Sync::time_left(Object &object, double now)
{
    double &since = object.came == 0 ? object.made_at : object.came;

    object.passed = std::min(object.passed + std::max(now - since, 0.0), kTimeSaved);
    since = std::max(since, now);

    return object.passed;
}

/**
 * Where a player was with an object that goes now
 */
void Sync::remember_place(Object &object, double now)
{
    // Players that left long ago go first, a room has fewer than this
    if (makers_.size() >= kMaxMakers && !makers_.contains(object.owner))
    {
        std::erase_if(makers_, [now](const auto &entry) { return now - std::max(entry.second.gone_at, entry.second.at) > 60; });
    }

    // Nobody knows yet whether it could get there, the place before it stays the last one
    if (!object.from.empty())
    {
        return;
    }

    Maker &maker = makers_[object.owner];

    maker.last = object.position;
    maker.gone_at = now;
    maker.passed = time_left(object, now);
}

/**
 * A player makes an object
 */
std::expected<uint32_t, std::string> Sync::spawn(const std::string &player, const json &data, double now)
{
    if (!data.is_object())
    {
        return std::unexpected("invalid_object");
    }

    // Objects the server moves come with the second part, a player only moves its own now
    if (auto authority = data.value("authority", std::string("player")); authority != "player")
    {
        return std::unexpected("invalid_authority");
    }

    int mine = static_cast<int>(std::ranges::count_if(objects_, [&player](const auto &entry) { return entry.second.owner == player; }));

    if (mine >= kMaxObjectsOfPlayer)
    {
        return std::unexpected("too_many_objects");
    }

    if (objects_.size() >= kMaxObjects)
    {
        return std::unexpected("room_full_of_objects");
    }

    // SDKs still send a shape and a speed for servers of before, here the template says them
    Object object;
    auto position = numbers<3>(data, "position", kMaxCoordinate, {0, 0, 0});
    auto rotation = numbers<4>(data, "rotation", 2, {0, 0, 0, 1});

    if (!position || !rotation)
    {
        return std::unexpected("invalid_object");
    }

    std::string prefab = data.value("prefab", std::string());
    json extra = data.contains("data") ? data["data"] : json(nullptr);

    if (prefab.size() > kMaxPrefab || (data.contains("prefab") && !data["prefab"].is_string()) || !ansekai::data::storable(extra) || extra.dump().size() > kMaxData)
    {
        return std::unexpected("invalid_object");
    }

    if (auto rules = prefabs_.find(prefab); rules != prefabs_.end())
    {
        object.rules = rules->second;
        object.ruled = true;
    }
    else
    {
        if (unknown_.size() < kMaxUnknown && unknown_.insert(prefab).second)
        {
            unknown_new_.push_back(prefab);
        }

        // Once the template names prefabs it names them all, a made up name would be a way around their rules
        if (!prefabs_.empty())
        {
            return std::unexpected("unknown_prefab");
        }
    }

    Maker &maker = makers_[player];

    double passed = std::max(now - maker.at, 0.0);

    maker.spawns = std::min(maker.spawns + passed * kSpawnsInSecond, kSpawnsAtOnce);
    maker.relocations = maker.relocations < 1 ? std::min(maker.relocations + passed / kRelocateAfter, 1.0) : maker.relocations;
    maker.at = now;

    if (maker.spawns < 1)
    {
        return std::unexpected("too_many_spawns");
    }

    object.position = *position;
    object.rotation = *rotation;

    // Taking an object away and making it again somewhere else is no way to travel. Near an object of the player or its last place the way there takes
    // time like a move, from what that one had left; anywhere else is free a few times, and then once in a while
    float speed = object.rules.max_speed * kSpeedSlack;
    std::vector<Object *> beside;

    for (auto &[id, other] : objects_)
    {
        if (other.owner == player && !other.server && other.from.empty() && distance(other.position, object.position) <= kNearOwn)
        {
            beside.push_back(&other);
        }
    }

    std::ranges::sort(beside, {}, [&object](const Object *other) { return distance(other->position, object.position); });

    // The new one carries the cost of its way, the one beside it goes on with its own time: a runner may throw as it likes, a hop from one to the next pays
    auto came_from = [&object, speed](const std::array<float, 3> &place, double left)
    {
        double after = left - distance(place, object.position) / speed;

        if (after >= -kDistanceSlack / speed && object.from.size() < kMaxSources)
        {
            object.from.push_back({place, std::min(after, kTimeAhead)});
        }
    };

    if (maker.last)
    {
        came_from(*maker.last, std::min(maker.passed + std::max(now - maker.gone_at, 0.0), kTimeSaved));
    }

    for (Object *other : beside)
    {
        came_from(other->position, time_left(*other, now));
    }

    if (!object.from.empty())
    {
        // The nearest object comes before the last place
        if (maker.last && object.from.size() > 1 && object.from.front().place == *maker.last)
        {
            std::ranges::rotate(object.from, object.from.begin() + 1);
        }

        object.passed = object.from.front().passed;
    }
    else if (maker.relocations >= 1)
    {
        maker.relocations -= 1;
        object.passed = kTimeAhead;
    }
    else
    {
        return std::unexpected("too_soon");
    }

    object.made_at = now;
    maker.spawns -= 1;
    object.id = next_++;
    object.owner = player;
    object.prefab = prefab;
    object.data = extra;

    spawned_.push_back(object.id);
    objects_.emplace(object.id, std::move(object));

    return objects_.rbegin()->first;
}

/**
 * A player takes away one of its objects
 */
bool Sync::despawn(const std::string &player, uint32_t object, double now)
{
    auto found = objects_.find(object);

    if (found == objects_.end() || found->second.owner != player || found->second.server)
    {
        return false;
    }

    remember_place(found->second, now);
    objects_.erase(found);

    // Nobody heard of one that comes and goes between two steps
    if (std::erase(spawned_, object) == 0)
    {
        despawned_.push_back(object);
    }

    return true;
}

/**
 * A player left
 */
void Sync::forget(const std::string &player, double now)
{
    seen_.erase(player);
    spectators_.erase(player);

    for (auto entry = objects_.begin(); entry != objects_.end();)
    {
        if (entry->second.owner == player && entry->second.server)
        {
            released_.push_back(entry->first);
            ++entry;
        }
        else if (entry->second.owner == player)
        {
            remember_place(entry->second, now);

            if (std::erase(spawned_, entry->first) == 0)
            {
                despawned_.push_back(entry->first);
            }

            entry = objects_.erase(entry);
        }
        else
        {
            ++entry;
        }
    }
}

/**
 * A move came
 */
void Sync::move(const std::string &player, const Move &move)
{
    auto found = objects_.find(move.object);

    if (found == objects_.end() || found->second.owner != player)
    {
        return;
    }

    auto &waiting = found->second.waiting;

    waiting.push_back(move);

    // A client that floods keeps its newest moves
    while (waiting.size() > 2 * kMovesInStep)
    {
        waiting.pop_front();
    }
}

/**
 * Check one move, a report when it broke a rule
 */
std::optional<Report> Sync::check(Object &object, const Move &move, const worlds::RoomWorld *world, double rtt, double wall_rtt, double now) const
{
    float went = distance(move.position, object.position);
    Report report;

    report.player = object.owner;
    report.object = object.id;

    if (auto fast = check_speed(object, move, went))
    {
        return fast;
    }

    if (world == nullptr)
    {
        return std::nullopt;
    }

    // The level and the doors that stood still long enough: a ball, the body of another player or a door that just moved is no wall
    std::vector<std::size_t> solid = walls(wall_rtt, now);

    // An object of the world a player holds is checked with its own shape, touching is no hit within the skin of a ball
    if (object.server)
    {
        if (went > 0.0001f)
        {
            if (auto hit = world->cast_object(object.index, object.position, move.position, move.rotation, solid); hit && hit->fraction > 0 && hit->fraction < 1)
            {
                report.kind = "wall";
                report.by = went * (1 - hit->fraction);
                return report;
            }
        }

        if (auto hit = world->cast_object(object.index, move.position, plus(move.position, {0, 0.001f, 0}), move.rotation, solid);
            hit && hit->fraction <= 0 && hit->depth > object.rules.skin)
        {
            report.kind = "inside";
            report.by = hit->depth;
            return report;
        }

        // Between two touches nothing but the level holds it up: it falls at least like a ball thrown at the last touch, the moves of the
        // client come a half round trip late. One that stays higher and has nothing under it floats
        double since = now - object.lift_at - std::min(rtt, 0.5) - 0.1;

        if (!object.kinematic && object.lift_at > 0 && since > 0)
        {
            float t = static_cast<float>(since);
            float highest = object.lift_from[1] + std::max(object.lift_speed, 0.0f) * t - 0.5f * kGravity * t * t + kFloatSlack;

            if (move.position[1] > highest)
            {
                auto below = world->cast_object(object.index, move.position, plus(move.position, {0, -0.06f, 0}), move.rotation, solid);

                if (!below || below->fraction >= 1)
                {
                    report.kind = "float";
                    report.by = move.position[1] - highest;
                    return report;
                }
            }
        }

        return std::nullopt;
    }

    // Nobody said how big this one is or where its place is on it: a wall in its way proves nothing
    return object.ruled ? check_way(object, object.position, move.position, move.rotation, *world, wall_rtt, now) : std::nullopt;
}

/**
 * Is a wall in the way of an object of a player, or its end inside of one
 */
std::optional<Report> Sync::check_way(const Object &object, const std::array<float, 3> &start, const std::array<float, 3> &end, const std::array<float, 4> &rotation,
                                      const worlds::RoomWorld &world, double wall_rtt, double now) const
{
    std::vector<std::size_t> solid = walls(wall_rtt, now);
    float went = distance(start, end);
    Report report;

    report.player = object.owner;
    report.object = object.id;

    float lift = 0;
    CastShape shape = checked_shape(object.rules.shape, object.rules.skin, object.rules.step, lift);
    std::array<float, 3> offset = plus(object.rules.center, {0, lift, 0});
    std::array<float, 4> turn = shape.kind == CastShape::Kind::Box ? rotation : std::array<float, 4>{0, 0, 0, 1};
    std::array<float, 3> from = plus(start, offset);
    std::array<float, 3> to = plus(end, offset);

    // The way there: a hit before the end went through something; a hit at the very start means the last place already touched it, only the end counts then
    if (went > 0.0001f)
    {
        if (auto hit = world.cast(shape, from, to, turn, &solid); hit && hit->fraction > 0 && hit->fraction < 1)
        {
            report.kind = "wall";
            report.by = went * (1 - hit->fraction);
            return report;
        }
    }

    // The end: deeper in the world than the skin is standing in a wall
    if (auto hit = world.cast(shape, to, plus(to, {0, 0.001f, 0}), turn, &solid); hit && hit->fraction <= 0 && hit->depth > object.rules.skin)
    {
        report.kind = "inside";
        report.by = hit->depth;
        return report;
    }

    return std::nullopt;
}

/**
 * Did an object have the time to go this far. The client says how long it took and the server sees how long it really was, what a move doesn't use
 * stays for the next ones: a client that draws between two steps of its physics moves in jumps. The jitter of the network is given once and not
 * with every move, so many small moves go no further than one long one
 */
std::optional<Report> Sync::check_speed(Object &object, const Move &move, float went) const
{
    float speed = (object.server ? kHeldSpeed : object.rules.max_speed) * kSpeedSlack;
    double needed = went / speed;
    double owed = kDistanceSlack / speed; // A little more than there is may be taken, the next moves pay it back

    // The clock of a client may go back, with its first ping it learns the one of the room. After a pause of the network its moves come in a bunch, what
    // went by meanwhile is there for all of them
    object.claimed = std::min(object.claimed, kTimeAhead) + std::max(move.time - object.time, 0.0);
    object.passed = std::min(object.passed + std::max(move.came - object.came, 0.0), kTimeSaved);
    object.time = move.time;
    object.came = std::max(object.came, move.came);

    double left = std::min(object.claimed, object.passed);

    if (needed <= left + owed)
    {
        object.claimed -= needed;
        object.passed -= needed;

        return std::nullopt;
    }

    float allowed = static_cast<float>(std::max(left + owed, 0.0)) * speed;
    Report report;

    report.player = object.owner;
    report.object = object.id;
    report.kind = went > allowed * kTeleport + 1 ? "teleport" : "speed";
    report.by = went - allowed;

    return report;
}

/**
 * The owner goes back to the last accepted place and drops what it sent after
 */
void Sync::refuse(Object &object, uint64_t seq, double now, SyncOutput &output)
{
    object.epoch++;
    object.seq = seq;
    object.velocity = {0, 0, 0};
    object.waiting.clear();
    object.correction = {{"object", object.id},
                         {"epoch", object.epoch},
                         {"seq", seq},
                         {"position", vector_json(object.position)},
                         {"rotation", json::array({object.rotation[0], object.rotation[1], object.rotation[2], object.rotation[3]})},
                         {"velocity", vector_json(object.velocity)}};
    object.corrected_at = now;
    output.owner_events.push_back({object.owner, object.correction});
}

/**
 * A new object near other places of its player: a wall between them is in its way like in the way of a move. When it can't have come from any of them it
 * stands at the first one, unless the player may still show up anywhere
 */
void Sync::arrive(Object &object, const worlds::RoomWorld *world, double now, SyncOutput &output)
{
    std::vector<Source> from = std::exchange(object.from, {});

    if (world == nullptr || !object.ruled)
    {
        return;
    }

    std::optional<Report> report;

    for (const Source &source : from)
    {
        auto wall = check_way(object, source.place, object.position, object.rotation, *world, 0, now);

        // It came from there, with the time that was left there
        if (!wall)
        {
            object.passed += source.passed - from.front().passed;
            return;
        }

        report = report ? report : wall;
    }

    if (Maker &maker = makers_[object.owner]; maker.relocations >= 1)
    {
        maker.relocations -= 1;
        return;
    }

    object.position = from.front().place;
    blame(*report, 0.35, now);
    refuse(object, object.seq, now, output);
    output.reports.push_back(*report);
}

/**
 * Add to the suspicion of a player
 */
void Sync::blame(Report &report, double weight, double now)
{
    auto &suspicion = suspicion_[report.player];

    suspicion.score = suspicion.score * std::exp(-(now - suspicion.at) / kFadeSeconds) + weight;
    suspicion.at = now;
    report.suspicion = 1 - std::exp(-suspicion.score);
}

/**
 * The objects of the world become objects of the server
 */
void Sync::add_world(const worlds::RoomWorld &world)
{
    for (std::size_t index = 0; index < world.objects() && objects_.size() < kMaxObjects; index++)
    {
        auto state = world.state(index);
        Object object;

        object.id = next_++;
        object.key = world.key(index);
        object.index = index;
        object.server = true;
        object.kinematic = world.kinematic(index);
        object.rules.skin = 0.05f;
        object.position = state.position;
        object.rotation = state.rotation;
        object.velocity = state.velocity;
        spawned_.push_back(object.id);
        objects_.emplace(object.id, std::move(object));
    }
}

/**
 * Check the moves that came
 */
SyncOutput Sync::step(worlds::RoomWorld *world, double now, double seconds, const std::map<std::string, double> &pings, const std::map<std::string, double> &lowest)
{
    SyncOutput output;

    for (uint32_t id : std::exchange(spawned_, {}))
    {
        Object &object = objects_.at(id);

        if (!object.from.empty())
        {
            arrive(object, world, now, output);
        }

        output.spawned.push_back(spawned_json(object));
    }

    output.despawned = std::exchange(despawned_, {});
    output.authority = std::exchange(reclaimed_, {});

    // The bodies of the objects of players that went leave the world, the objects of the world they held go back to the server
    if (world != nullptr)
    {
        for (uint32_t object : output.despawned)
        {
            world->drop_player(object);
        }

        for (uint32_t id : std::exchange(released_, {}))
        {
            if (auto found = objects_.find(id); found != objects_.end() && found->second.server && !found->second.owner.empty())
            {
                take_back(found->second, output, *world);
            }
        }
    }

    if (!output.despawned.empty() && objects_.empty())
    {
        emptied_at_ = now;
    }

    for (auto &[id, object] : objects_)
    {
        int taken = 0;

        // An object of the world moves with physics on the server, unless a player holds it: then its moves are checked like any other
        if (object.server && object.owner.empty())
        {
            continue;
        }

        while (!object.waiting.empty() && taken < kMovesInStep)
        {
            Move move = object.waiting.front();

            object.waiting.pop_front();

            // A move from before the last correction came from a refused place, one that isn't newer came late. Moves of an older epoch that keep
            // coming after a round trip mean the correction got lost, a UDP push isn't sent twice: it goes again, at most twice a second
            if (move.epoch < object.epoch && !object.correction.is_null() && now - object.corrected_at >= kCorrectAgain)
            {
                auto ping = pings.find(object.owner);

                if (now - object.corrected_at >= std::max(kCorrectAgain, 2 * (ping != pings.end() ? ping->second : 0.0)))
                {
                    object.corrected_at = now;
                    output.owner_events.push_back({object.owner, object.correction});
                }
            }

            if (move.epoch != object.epoch || move.seq <= object.seq)
            {
                continue;
            }

            taken++;

            // The clock of an object runs from the moment it was made or held: the way of the first move took as long as that, whatever time the client has
            if (object.came == 0)
            {
                object.time = move.time - std::clamp(move.came - object.made_at, 0.0, kTimeSaved);
                object.came = std::min(object.made_at, move.came);
                object.claimed = 0;
            }

            auto ping = pings.find(object.owner);
            auto least = lowest.find(object.owner);
            double rtt = ping != pings.end() ? ping->second : 0.2;
            auto report = check(object, move, world, rtt, least != lowest.end() ? least->second : rtt, now);

            if (!report)
            {
                object.position = move.position;
                object.rotation = move.rotation;
                object.velocity = slower(move.velocity, (object.server ? kHeldSpeed : object.rules.max_speed) * kSpeedSlack);
                object.seq = move.seq;
                object.changed = true;

                if (object.server && world != nullptr)
                {
                    world->hold(object.index, object.position, object.rotation);
                }

                continue;
            }

            // The owner goes back to the last accepted place and drops what it sent after, from the next epoch on
            double weight = report->kind == "teleport"                              ? 0.5
                            : report->kind == "wall"                                ? 0.35
                            : report->kind == "inside" || report->kind == "float" ? 0.25
                                                                                    : 0.05 + 0.15 * std::min(report->by, 1.0);

            blame(*report, weight, now);
            refuse(object, move.seq, now, output);
            output.reports.push_back(*report);
            break;
        }
    }

    if (world == nullptr)
    {
        return output;
    }

    // The world moves on: the body of each object of a player goes where the room accepted it and pushes, then the objects of the server
    // say where they are now; one that sleeps changes nothing and costs no snapshot
    for (const auto &[id, object] : objects_)
    {
        if (!object.server)
        {
            world->put_player(id, object.rules.shape, plus(object.position, object.rules.center), object.rotation);
        }
    }

    world->step(seconds);

    for (auto &[id, object] : objects_)
    {
        if (!object.server || !object.owner.empty())
        {
            continue;
        }

        auto state = world->state(object.index);
        float turned = std::fabs(state.rotation[0] - object.rotation[0]) + std::fabs(state.rotation[1] - object.rotation[1]) +
                       std::fabs(state.rotation[2] - object.rotation[2]) + std::fabs(state.rotation[3] - object.rotation[3]);

        if (distance(state.position, object.position) > 0.0005f || turned > 0.0005f || distance(state.velocity, object.velocity) > 0.001f)
        {
            object.position = state.position;
            object.rotation = state.rotation;
            object.velocity = state.velocity;
            object.moved_at = now;
            object.changed = true;
        }
    }

    // A player that touches an object of the world holds it, it moves at once on its screen; a second after its last touch the server has it again
    for (auto &[id, object] : objects_)
    {
        if (!object.server || object.kinematic)
        {
            continue;
        }

        std::vector<std::string> touchers;

        // How fast it really went since the step before, its client may say anything
        object.went = seconds > 0 ? distance(object.position, object.step_from) / static_cast<float>(seconds) : object.went;
        object.step_from = object.position;

        // Held up in the air too long: the server has it again and that player rests, a ball glued to a body falls. On the floor a player dribbles
        // as long as it pushes the ball
        if (!object.owner.empty())
        {
            auto below = world->cast_object(object.index, object.position, plus(object.position, {0, -0.06f, 0}), object.rotation, {});

            if (below && below->fraction < 1)
            {
                object.air_since = 0;
            }
            else if (object.air_since == 0)
            {
                object.air_since = now;
            }
            else if (now - object.air_since > kAirMost)
            {
                object.rest_player = object.owner;
                object.rest_until = now + kHoldRest;
                take_back(object, output, *world);
                continue;
            }

            // On the floor a body only pushes too: a held object that keeps coming toward the body of its holder is glued to its feet
            std::array<float, 3> went = {object.position[0] - object.pull_from[0], 0, object.position[2] - object.pull_from[2]};

            object.pull_from = object.position;
            object.pull = std::max(0.0f, object.pull - kPullFade * static_cast<float>(seconds));

            for (uint32_t body : world->touching(object.index, kPullNear))
            {
                auto found = objects_.find(body);

                if (found == objects_.end() || found->second.server || found->second.owner != object.owner)
                {
                    continue;
                }

                std::array<float, 3> middle = plus(found->second.position, found->second.rules.center);
                float x = object.position[0] - middle[0];
                float z = object.position[2] - middle[2];
                float across = std::sqrt(x * x + z * z);

                // Right above or under the body it is carried, not pulled
                if (across > 0.05f)
                {
                    object.pull += std::max(0.0f, -(went[0] * x + went[2] * z) / across);
                }

                break;
            }

            if (object.pull > kPullMost)
            {
                object.rest_player = object.owner;
                object.rest_until = now + kHoldRest;
                take_back(object, output, *world);
                continue;
            }
        }

        for (uint32_t body : world->touching(object.index, kTouchMargin))
        {
            if (auto found = objects_.find(body); found != objects_.end() && !found->second.server && std::ranges::find(touchers, found->second.owner) == touchers.end() &&
                                                  !(found->second.owner == object.rest_player && now < object.rest_until))
            {
                touchers.push_back(found->second.owner);
            }
        }

        if (object.owner.empty())
        {
            if (!touchers.empty())
            {
                give(object, touchers.front(), now, output, *world);
            }

            continue;
        }

        if (std::ranges::find(touchers, object.owner) != touchers.end())
        {
            object.touched_at = now;
            object.lift_from = object.position;
            object.lift_speed = std::min(object.velocity[1], kKickUp);
            object.lift_at = now;
        }
        else if (!touchers.empty() && now - object.touched_at > kTakeAfter && std::min(distance(object.velocity, {0, 0, 0}), object.went) < kTakeBelow)
        {
            give(object, touchers.front(), now, output, *world);
        }
        else if (now - object.touched_at > kHoldSeconds)
        {
            take_back(object, output, *world);
        }
    }

    return output;
}

/**
 * A player holds an object of the world, its moves start a new epoch
 */
void Sync::give(Object &object, const std::string &player, double now, SyncOutput &output, worlds::RoomWorld &world)
{
    object.last_holder = object.owner;
    object.owner = player;
    object.air_since = 0;
    object.pull = 0;
    object.pull_from = object.position;
    object.lift_from = object.position;
    object.lift_speed = std::min(object.velocity[1], kKickUp);
    object.lift_at = now;
    object.epoch++;
    object.seq = 0;
    object.time = 0;
    object.came = 0;
    object.made_at = now;
    object.passed = kTimeAhead;
    object.touched_at = now;
    object.correction = nullptr;
    object.waiting.clear();
    world.hold(object.index, object.position, object.rotation);
    output.authority.push_back(authority_json(object));
}

/**
 * The server moves it again, from the last state it accepted with its speed
 */
void Sync::take_back(Object &object, SyncOutput &output, worlds::RoomWorld &world)
{
    object.last_holder = object.owner;
    object.owner.clear();
    object.epoch++;
    object.correction = nullptr;
    object.waiting.clear();
    object.changed = true;
    world.let_go(object.index, object.velocity);
    output.authority.push_back(authority_json(object));
}

void Sync::reclaim(std::size_t index, worlds::RoomWorld &world)
{
    for (auto &[id, object] : objects_)
    {
        if (object.server && object.index == index && !object.owner.empty())
        {
            SyncOutput told;

            take_back(object, told, world);
            reclaimed_.insert(reclaimed_.end(), told.authority.begin(), told.authority.end());
        }
    }
}

bool Sync::sees(const std::string &viewer, uint32_t id) const
{
    auto object = objects_.find(id);
    auto seen = seen_.find(viewer);

    return object != objects_.end() && (object->second.owner == viewer || object->second.last_holder == viewer || (seen != seen_.end() && seen->second.contains(id)));
}

json Sync::authority_json(const Object &object) const
{
    return {{"object", object.id},
            {"owner", object.owner.empty() ? json(nullptr) : json(object.owner)},
            {"epoch", object.epoch},
            {"position", vector_json(object.position)},
            {"rotation", json::array({object.rotation[0], object.rotation[1], object.rotation[2], object.rotation[3]})},
            {"velocity", vector_json(object.velocity)}};
}

/**
 * The kinematic objects of the world that stood still long enough to be walls to a player of this round trip
 */
std::vector<std::size_t> Sync::walls(double rtt, double now) const
{
    std::vector<std::size_t> solid;

    for (const auto &[id, object] : objects_)
    {
        if (object.server && object.kinematic && object.owner.empty() && now - object.moved_at >= std::min(rtt, kWallRtt) + kSettled)
        {
            solid.push_back(object.index);
        }
    }

    return solid;
}

/**
 * The player that holds an object of the world
 */
std::string Sync::holder(const std::string &key) const
{
    for (const auto &[id, object] : objects_)
    {
        if (object.server && object.key == key)
        {
            return object.owner;
        }
    }

    return "";
}

/**
 * How far a player sees
 */
void Sync::set_interest(float radius)
{
    interest_ = std::max(radius, 0.0f);
}

/**
 * Let a player see every object
 */
void Sync::spectate(const std::string &player, bool on)
{
    on ? (void)spectators_.insert(player) : (void)spectators_.erase(player);
}

/**
 * The objects a player sees: every one but its own, or with an interest those near one of its own; one it saw already stays a tenth further,
 * an object on the edge doesn't come and go every step
 */
std::set<uint32_t> Sync::visible(const std::string &viewer) const
{
    std::vector<std::array<float, 3>> anchors;
    std::set<uint32_t> shown;
    auto seen = seen_.find(viewer);

    for (const auto &[id, object] : objects_)
    {
        if (object.owner == viewer)
        {
            anchors.push_back(object.position);
        }
    }

    // One that waits to come back sees what is around the place it went from
    if (auto maker = makers_.find(viewer); anchors.empty() && maker != makers_.end() && maker->second.last)
    {
        anchors.push_back(*maker->second.last);
    }

    bool everything = interest_ <= 0 || spectators_.contains(viewer);

    for (const auto &[id, object] : objects_)
    {
        if (object.owner == viewer)
        {
            continue;
        }

        if (everything)
        {
            shown.insert(id);
            continue;
        }

        float reach = interest_ * (seen != seen_.end() && seen->second.contains(id) ? 1.1f : 1.0f);

        if (std::ranges::any_of(anchors, [&](const auto &anchor) { return distance(anchor, object.position) <= reach; }))
        {
            shown.insert(id);
        }
    }

    return shown;
}

/**
 * What a player gets after a step
 */
View Sync::view(const std::string &viewer, bool greeted, const SyncOutput &output, double now, bool full)
{
    View view;
    std::set<uint32_t> shown = visible(viewer);
    std::set<uint32_t> &seen = seen_[viewer];
    std::set<uint32_t> entering;

    if (greeted)
    {
        for (uint32_t id : shown)
        {
            view.spawned.push_back(spawned_json(objects_.at(id)));
        }
    }
    else
    {
        for (const json &spawned : output.spawned)
        {
            if (shown.contains(spawned["object"].get<uint32_t>()))
            {
                view.spawned.push_back(spawned);
                entering.insert(spawned["object"].get<uint32_t>());
            }
        }

        // An object that came near: the player hears of it as if it was just made
        for (uint32_t id : shown)
        {
            if (!seen.contains(id) && !entering.contains(id))
            {
                view.spawned.push_back(spawned_json(objects_.at(id)));
                entering.insert(id);
            }
        }
    }

    // Only what was on the screen of the player goes from it
    for (uint32_t id : output.despawned)
    {
        if (seen.contains(id))
        {
            view.despawned.push_back(id);
        }
    }

    // An object of the world this player holds stays on its screen, and when the server has it again the player knows it already
    std::set<uint32_t> held;

    for (const auto &[id, object] : objects_)
    {
        if (object.server && object.owner == viewer)
        {
            held.insert(id);

            // One it touched before it ever heard of it, like a ball beside the place it came in at: it hears that the object is there first and that
            // it holds it after that. With its name as the owner a client would take it for a body it made itself
            if (greeted || !seen.contains(id))
            {
                view.spawned.push_back(spawned_json(object));
                view.spawned.back()["owner"] = "";
            }
        }
    }

    // One that went too far goes from the screen of the player as if it was taken away
    for (uint32_t id : seen)
    {
        if (!shown.contains(id) && !held.contains(id) && objects_.contains(id))
        {
            view.despawned.push_back(id);
        }
    }

    seen = shown;
    seen.insert(held.begin(), held.end());
    view.packets = snapshot(viewer, now, full || greeted, shown, entering);

    return view;
}

/**
 * The objects with their accepted state, for the code of the room
 */
json Sync::listing(const std::optional<std::string> &owner) const
{
    json listed = json::array();

    for (const auto &[id, object] : objects_)
    {
        if (owner && object.owner != *owner)
        {
            continue;
        }

        json item = {{"object", id},
                     {"owner", object.owner},
                     {"prefab", object.prefab},
                     {"position", vector_json(object.position)},
                     {"rotation", json::array({object.rotation[0], object.rotation[1], object.rotation[2], object.rotation[3]})},
                     {"velocity", vector_json(object.velocity)}};

        if (object.server)
        {
            item["key"] = object.key;
        }

        listed.push_back(std::move(item));
    }

    return listed;
}

/**
 * The objects a player sees
 */
std::vector<json> Sync::everything(const std::string &viewer) const
{
    std::vector<json> all;

    for (uint32_t id : visible(viewer))
    {
        all.push_back(spawned_json(objects_.at(id)));
    }

    return all;
}

/**
 * What changed for one player
 */
std::vector<std::string> Sync::snapshot(const std::string &viewer, double now, bool full, const std::set<uint32_t> &shown, const std::set<uint32_t> &entering) const
{
    std::vector<std::string> packets;
    ansekai::wire::Writer body;
    std::size_t count = 0;
    auto total = static_cast<uint64_t>(shown.size());

    auto close = [&](bool last)
    {
        // A full snapshot goes even with nothing in it, a client that missed the despawn of the last object learns it from that
        if (count == 0 && !(last && full && packets.empty()))
        {
            return;
        }

        ansekai::wire::Writer packet;

        packet.byte(ansekai::plugins::replica::kSync);
        packet.f64(now);
        packet.byte(full ? 1 : 0);

        // A full snapshot has every object but the viewer's own, cut in packets: each says how many there are in all, so a client that got
        // them all drops the objects it has and the room hasn't, one that missed a part drops nothing
        if (full)
        {
            packet.varint(total);
        }
        packet.varint(count);
        packet.raw(body.take());
        packets.push_back(packet.take());
        body = {};
        count = 0;
    };

    for (const auto &[id, object] : objects_)
    {
        if (object.owner == viewer || !shown.contains(id) || (!full && !object.changed && !entering.contains(id)))
        {
            continue;
        }

        body.varint(id);

        for (float value : object.position)
        {
            body.f32(value);
        }

        for (float value : object.rotation)
        {
            body.f32(value);
        }

        for (float value : object.velocity)
        {
            body.f32(value);
        }

        // An entry is at most 45 bytes, a packet stays in one datagram
        if (++count * 45 + 20 > kMaxSnapshotSize)
        {
            close(false);
        }
    }

    close(true);

    return packets;
}

/**
 * Everything was sent
 */
void Sync::sent()
{
    for (auto &[id, object] : objects_)
    {
        object.changed = false;
        object.last_holder.clear(); // It heard that it let go, from here on it sees the object like everyone
    }
}

/**
 * How much the moves of a player broke the rules lately
 */
double Sync::suspicion(const std::string &player, double now) const
{
    auto found = suspicion_.find(player);

    return found == suspicion_.end() ? 0 : 1 - std::exp(-found->second.score * std::exp(-(now - found->second.at) / kFadeSeconds));
}

bool Sync::idle(double now) const
{
    return objects_.empty() && spawned_.empty() && despawned_.empty() && now - emptied_at_ >= kFarewellSeconds;
}

json Sync::spawned_json(const Object &object) const
{
    json spawned = {{"object", object.id},
                    {"owner", object.owner},
                    {"prefab", object.prefab},
                    {"data", object.data},
                    {"authority", object.server ? "server" : "player"},
                    {"position", vector_json(object.position)},
                    {"rotation", json::array({object.rotation[0], object.rotation[1], object.rotation[2], object.rotation[3]})}};

    // An object of the world is in the scene of every client already, it finds it by the key its editor gave it
    if (object.server)
    {
        spawned["key"] = object.key;
    }

    return spawned;
}
