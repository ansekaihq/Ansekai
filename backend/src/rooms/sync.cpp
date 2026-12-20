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
using ansekai::worlds::CastShape;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr double kTimeSlack = 0.25;          // Seconds a move may come later than the one before it, the jitter of a network
constexpr double kCorrectAgain = 0.5;        // Seconds before a correction goes again to a client that still moves from the refused place
constexpr double kFarewellSeconds = 5;       // Full snapshots go on this long after the last object went, its despawn may have been lost
constexpr float kDistanceSlack = 0.25f;      // Meters a move may go past its speed, floats and the step of a client
constexpr float kSpeedSlack = 1.1f;          // And ten percent of its speed
constexpr float kTeleport = 3.0f;            // A move this many times past its limit is a jump
constexpr double kFadeSeconds = 30;          // Suspicion halves a bit faster than this, a player who stopped breaking rules is clean again soon
constexpr std::size_t kMaxPrefab = 128;
constexpr std::size_t kMaxData = 1024;
constexpr float kMaxSize = 20;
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

    json vector_json(const std::array<float, 3> &value)
    {
        return json::array({value[0], value[1], value[2]});
    }
} // namespace

/**
 * A player makes an object
 */
std::expected<uint32_t, std::string> Sync::spawn(const std::string &player, const json &data)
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

    Object object;
    const json &shape = data.contains("shape") && data["shape"].is_object() ? data["shape"] : json::object();
    std::string kind = shape.value("kind", std::string("capsule"));
    auto radius = number(shape, "radius", 0.01f, kMaxSize, 0.4f);
    auto height = number(shape, "height", 0, kMaxSize, 1.0f);
    auto size = numbers<3>(shape, "size", kMaxSize, {1, 1, 1});
    auto center = numbers<3>(shape, "center", kMaxSize, {0, 0, 0});
    auto speed = number(data, "maxSpeed", 0, 1000, 0);
    auto step = number(data, "step", 0, 2, 0.3f);
    auto skin = number(data, "skin", 0, 0.5f, 0.08f);
    auto position = numbers<3>(data, "position", kMaxCoordinate, {0, 0, 0});
    auto rotation = numbers<4>(data, "rotation", 2, {0, 0, 0, 1});

    if (!radius || !height || !size || !center || !speed || !step || !skin || !position || !rotation || (kind != "capsule" && kind != "sphere" && kind != "box"))
    {
        return std::unexpected("invalid_object");
    }

    if (std::ranges::any_of(*size, [](float value) { return value < 0.01f; }))
    {
        return std::unexpected("invalid_object");
    }

    std::string prefab = data.value("prefab", std::string());
    json extra = data.contains("data") ? data["data"] : json(nullptr);

    if (prefab.size() > kMaxPrefab || (data.contains("prefab") && !data["prefab"].is_string()) || !ansekai::data::storable(extra) || extra.dump().size() > kMaxData)
    {
        return std::unexpected("invalid_object");
    }

    object.id = next_++;
    object.owner = player;
    object.prefab = prefab;
    object.data = extra;
    object.shape.kind = kind == "sphere" ? CastShape::Kind::Sphere : kind == "box" ? CastShape::Kind::Box : CastShape::Kind::Capsule;
    object.shape.radius = *radius;
    object.shape.half_height = *height / 2;
    object.shape.half_extents = {(*size)[0] / 2, (*size)[1] / 2, (*size)[2] / 2};
    object.center = *center;
    object.max_speed = *speed;
    object.step_height = *step;
    object.skin = *skin;
    object.position = *position;
    object.rotation = *rotation;

    spawned_.push_back(spawned_json(object));
    objects_.emplace(object.id, std::move(object));

    return objects_.rbegin()->first;
}

/**
 * A player takes away one of its objects
 */
bool Sync::despawn(const std::string &player, uint32_t object)
{
    auto found = objects_.find(object);

    if (found == objects_.end() || found->second.owner != player)
    {
        return false;
    }

    objects_.erase(found);
    despawned_.push_back(object);

    return true;
}

/**
 * A player left
 */
void Sync::forget(const std::string &player)
{
    for (auto entry = objects_.begin(); entry != objects_.end();)
    {
        if (entry->second.owner == player)
        {
            despawned_.push_back(entry->first);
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
std::optional<Report> Sync::check(const Object &object, const Move &move, const worlds::RoomWorld *world, double rtt) const
{
    // The client says how long it took, the server says how long it took to arrive: a client can't claim more time than it had
    double claimed = std::max(move.time - object.time, 0.0);
    double arrived = std::max(move.came - object.came, 0.0) + kTimeSlack + std::min(rtt, 0.5) / 2;
    double seconds = std::min(claimed, arrived);
    float went = distance(move.position, object.position);
    Report report;

    report.player = object.owner;
    report.object = object.id;

    if (object.max_speed > 0)
    {
        float allowed = object.max_speed * static_cast<float>(seconds) * kSpeedSlack + kDistanceSlack;

        if (went > allowed)
        {
            report.kind = went > allowed * kTeleport + 1 ? "teleport" : "speed";
            report.by = went - allowed;
            return report;
        }
    }

    if (world == nullptr)
    {
        return std::nullopt;
    }

    float lift = 0;
    CastShape shape = checked_shape(object.shape, object.skin, object.step_height, lift);
    std::array<float, 3> offset = plus(object.center, {0, lift, 0});
    std::array<float, 4> turn = shape.kind == CastShape::Kind::Box ? move.rotation : std::array<float, 4>{0, 0, 0, 1};
    std::array<float, 3> from = plus(object.position, offset);
    std::array<float, 3> to = plus(move.position, offset);

    // The way there: a hit before the end went through something; a hit at the very start means the last place already touched it, only the end counts then
    if (went > 0.0001f)
    {
        if (auto hit = world->cast(shape, from, to, turn); hit && hit->fraction > 0 && hit->fraction < 1)
        {
            report.kind = "wall";
            report.by = went * (1 - hit->fraction);
            return report;
        }
    }

    // The end: deeper in the world than the skin is standing in a wall
    if (auto hit = world->cast(shape, to, plus(to, {0, 0.001f, 0}), turn); hit && hit->fraction <= 0 && hit->depth > object.skin)
    {
        report.kind = "inside";
        report.by = hit->depth;
        return report;
    }

    return std::nullopt;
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
 * Check the moves that came
 */
SyncOutput Sync::step(const worlds::RoomWorld *world, double now, const std::map<std::string, double> &pings)
{
    SyncOutput output;

    output.spawned = std::exchange(spawned_, {});
    output.despawned = std::exchange(despawned_, {});

    if (!output.despawned.empty() && objects_.empty())
    {
        emptied_at_ = now;
    }

    for (auto &[id, object] : objects_)
    {
        int taken = 0;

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

            // The first move of an object starts its clock
            if (object.came == 0)
            {
                object.time = move.time;
                object.came = move.came;
            }

            auto ping = pings.find(object.owner);
            auto report = check(object, move, world, ping != pings.end() ? ping->second : 0.2);

            if (!report)
            {
                object.position = move.position;
                object.rotation = move.rotation;
                object.velocity = move.velocity;
                object.time = move.time;
                object.came = move.came;
                object.seq = move.seq;
                object.changed = true;
                continue;
            }

            // The owner goes back to the last accepted place and drops what it sent after, from the next epoch on
            double weight = report->kind == "teleport" ? 0.5 : report->kind == "wall" ? 0.35 : report->kind == "inside" ? 0.25 : 0.05 + 0.15 * std::min(report->by, 1.0);

            blame(*report, weight, now);
            object.epoch++;
            object.seq = move.seq;
            object.velocity = {0, 0, 0};
            object.waiting.clear();
            object.correction = {{"object", id},
                                 {"epoch", object.epoch},
                                 {"seq", move.seq},
                                 {"position", vector_json(object.position)},
                                 {"rotation", json::array({object.rotation[0], object.rotation[1], object.rotation[2], object.rotation[3]})},
                                 {"velocity", vector_json(object.velocity)}};
            object.corrected_at = now;
            output.owner_events.push_back({object.owner, object.correction});
            output.reports.push_back(*report);
            break;
        }
    }

    return output;
}

/**
 * The objects there are
 */
std::vector<json> Sync::everything() const
{
    std::vector<json> all;

    for (const auto &[id, object] : objects_)
    {
        all.push_back(spawned_json(object));
    }

    return all;
}

/**
 * What changed for one player
 */
std::vector<std::string> Sync::snapshot(const std::string &viewer, double now, bool full) const
{
    std::vector<std::string> packets;
    ansekai::wire::Writer body;
    std::size_t count = 0;
    auto total = static_cast<uint64_t>(std::ranges::count_if(objects_, [&viewer](const auto &entry) { return entry.second.owner != viewer; }));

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
        if (object.owner == viewer || (!full && !object.changed))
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
    return {{"object", object.id},
            {"owner", object.owner},
            {"prefab", object.prefab},
            {"data", object.data},
            {"position", vector_json(object.position)},
            {"rotation", json::array({object.rotation[0], object.rotation[1], object.rotation[2], object.rotation[3]})}};
}
