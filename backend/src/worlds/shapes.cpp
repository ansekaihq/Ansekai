#include "ansekai/worlds/shapes.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/plugins/physics.hpp"
#include "ansekai/storage/storage.hpp"

// Jolt.h comes first, every other header of Jolt needs it
#include <Jolt/Jolt.h>

#include <Jolt/Geometry/IndexedTriangle.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <format>
#include <future>
#include <map>
#include <mutex>
#include <semaphore>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::worlds::Body;
using ansekai::worlds::Built;
using ansekai::worlds::Motion;
using ansekai::worlds::ShapeType;
using ansekai::worlds::World;
using Made = std::expected<std::shared_ptr<const Built>, std::string>;

/**
 * Constants
 */
constexpr float kConvexRadius = 0.05f; // Jolt rounds the corners of a convex shape by this, a thin box gets less

// One still body of a world in a room
struct ansekai::worlds::Built
{
    struct Part
    {
        JPH::Ref<JPH::Shape> shape;
        JPH::Vec3 position = JPH::Vec3::sZero();
        JPH::Quat rotation = JPH::Quat::sIdentity();
        float friction = 0.6f;
        float restitution = 0;
    };

    // An object that moves: its shape is its own, every room makes a body of it
    struct Object
    {
        JPH::Ref<JPH::Shape> shape;
        JPH::Vec3 position = JPH::Vec3::sZero();
        JPH::Quat rotation = JPH::Quat::sIdentity();
        float mass = 1;
        float friction = 0.6f;
        float restitution = 0;
    };

    std::vector<Part> parts;
    std::vector<Object> objects;
    std::vector<ansekai::worlds::MovingObject> moving; // The same objects, as a room knows them
    std::size_t bytes = 0;
};

namespace
{
    // Shapes of worlds outlive the rooms that made them, so their memory belongs to this and never to a machine of a room
    ansekai::plugins::physics::Host &worlds_host()
    {
        static ansekai::plugins::physics::Host host;

        return host;
    }

    JPH::Vec3 vec(const std::array<float, 3> &value)
    {
        return {value[0], value[1], value[2]};
    }

    JPH::Quat quat(const std::array<float, 4> &value)
    {
        return JPH::Quat(value[0], value[1], value[2], value[3]).Normalized();
    }

    std::vector<float> floats_of(const std::string &data, const ansekai::worlds::Part &part, std::size_t per_value)
    {
        std::vector<float> values(static_cast<std::size_t>(part.count) * per_value);

        std::memcpy(values.data(), data.data() + part.offset, values.size() * sizeof(float));

        return values;
    }

    std::expected<JPH::Ref<JPH::Shape>, std::string> made(const JPH::ShapeSettings::ShapeResult &result, const std::string &what)
    {
        if (result.HasError())
        {
            return std::unexpected(std::format("{}: {}", what, std::string(result.GetError())));
        }

        return result.Get();
    }

    // A primitive or a convex hull, it goes into the compound of its material
    std::expected<JPH::Ref<JPH::Shape>, std::string> convex_shape(const Body &body, const std::string &data, const std::string &what)
    {
        switch (body.type)
        {
        case ShapeType::Box:
        {
            float smallest = std::min({body.half_extents[0], body.half_extents[1], body.half_extents[2]});

            return made(JPH::BoxShapeSettings(vec(body.half_extents), std::min(kConvexRadius, smallest)).Create(), what);
        }
        case ShapeType::Sphere:
            return made(JPH::SphereShapeSettings(body.radius).Create(), what);
        case ShapeType::Capsule:
            return made(JPH::CapsuleShapeSettings(body.half_height, body.radius).Create(), what);
        case ShapeType::Cylinder:
            return made(JPH::CylinderShapeSettings(body.half_height, body.radius, std::min({kConvexRadius, body.half_height, body.radius})).Create(), what);
        case ShapeType::Convex:
        {
            auto values = floats_of(data, body.points, 3);
            JPH::Array<JPH::Vec3> points;

            for (std::size_t index = 0; index < values.size(); index += 3)
            {
                points.push_back({values[index], values[index + 1], values[index + 2]});
            }

            return made(JPH::ConvexHullShapeSettings(points, kConvexRadius).Create(), what);
        }
        default:
            return std::unexpected(what + ": not a convex shape");
        }
    }

    // Friction and restitution are of a body, the parts that share them share one body
    using Material = std::pair<float, float>;

    struct Group
    {
        JPH::StaticCompoundShapeSettings compound;
        int shapes = 0;
        JPH::VertexList vertices;
        JPH::IndexedTriangleList triangles;
    };

    Made make(const World &world)
    {
        ansekai::plugins::physics::start();

        auto built = std::make_shared<Built>();
        std::map<Material, Group> groups;

        for (std::size_t index = 0; index < world.bodies.size(); index++)
        {
            const Body &body = world.bodies[index];
            std::string what = std::format("bodies[{}]{}", index, body.name.empty() ? "" : " (" + body.name + ")");
            Group &group = groups[{body.friction, body.restitution}];
            JPH::Vec3 position = vec(body.position);
            JPH::Quat rotation = quat(body.rotation);

            if (body.type == ShapeType::Mesh)
            {
                // Every mesh of a material becomes one, in the space of the world: a scene of thousands of meshes stays a few bodies in a room
                auto values = floats_of(world.data, body.vertices, 3);
                auto first = static_cast<JPH::uint32>(group.vertices.size());

                for (std::size_t at = 0; at < values.size(); at += 3)
                {
                    JPH::Vec3 point = position + rotation * JPH::Vec3(values[at], values[at + 1], values[at + 2]);

                    group.vertices.push_back(JPH::Float3(point.GetX(), point.GetY(), point.GetZ()));
                }

                for (uint64_t at = 0; at < body.indices.count; at += 3)
                {
                    JPH::uint32 corners[3];

                    std::memcpy(corners, world.data.data() + body.indices.offset + at * 4, sizeof(corners));
                    group.triangles.push_back(JPH::IndexedTriangle(first + corners[0], first + corners[1], first + corners[2]));
                }

                continue;
            }

            if (body.type == ShapeType::Heightfield)
            {
                auto samples = floats_of(world.data, body.samples, 1);
                auto shape = made(JPH::HeightFieldShapeSettings(samples.data(), JPH::Vec3::sZero(), vec(body.scale), body.size).Create(), what);

                if (!shape)
                {
                    return std::unexpected(shape.error());
                }

                built->parts.push_back({*shape, position, rotation, body.friction, body.restitution});
                continue;
            }

            auto shape = convex_shape(body, world.data, what);

            if (!shape)
            {
                return std::unexpected(shape.error());
            }

            group.compound.AddShape(position, rotation, shape->GetPtr());
            group.shapes++;
        }

        for (auto &[material, group] : groups)
        {
            if (group.shapes > 0)
            {
                auto compound = made(group.compound.Create(), "the primitives");

                if (!compound)
                {
                    return std::unexpected(compound.error());
                }

                built->parts.push_back({*compound, JPH::Vec3::sZero(), JPH::Quat::sIdentity(), material.first, material.second});
            }

            if (!group.triangles.empty())
            {
                // Jolt drops triangles of no area, a mesh of nothing but those is no shape
                auto mesh = made(JPH::MeshShapeSettings(std::move(group.vertices), std::move(group.triangles)).Create(), "the meshes");

                if (!mesh)
                {
                    return std::unexpected(mesh.error());
                }

                built->parts.push_back({*mesh, JPH::Vec3::sZero(), JPH::Quat::sIdentity(), material.first, material.second});
            }
        }

        // An object keeps its own shape, around its own center, so it turns like the object in the editor
        for (std::size_t index = 0; index < world.objects.size(); index++)
        {
            const auto &object = world.objects[index];
            std::string what = std::format("objects[{}] ({})", index, object.key);
            auto shape = convex_shape(object.body, world.data, what);

            if (!shape)
            {
                return std::unexpected(shape.error());
            }

            built->objects.push_back({*shape, vec(object.body.position), quat(object.body.rotation), object.mass, object.body.friction, object.body.restitution});
            built->moving.push_back({object.key, object.body.name, object.motion});
        }

        JPH::Shape::VisitedShapes visited;

        for (const Built::Part &part : built->parts)
        {
            built->bytes += part.shape->GetStatsRecursive(visited).mSizeBytes;
        }

        for (const Built::Object &object : built->objects)
        {
            built->bytes += object.shape->GetStatsRecursive(visited).mSizeBytes;
        }

        if (built->bytes > ansekai::worlds::kMaxShapeMemory)
        {
            return std::unexpected(std::format("its shapes take {} MB, a world takes {} MB at most", built->bytes >> 20, ansekai::worlds::kMaxShapeMemory >> 20));
        }

        return built;
    }

    struct Cache
    {
        std::mutex mutex;
        std::unordered_map<std::string, std::weak_ptr<const Built>> made;
        std::unordered_map<std::string, std::shared_future<Made>> making; // Two rooms that open with the same world wait for one build
        std::deque<std::pair<std::string, std::shared_ptr<const Built>>> kept; // Used lately with their game, the next room doesn't build them again
    };

    Cache &cache()
    {
        static Cache instance;

        return instance;
    }

    // What the shapes of every game may take on this machine
    int64_t total_limit()
    {
        static const int64_t limit = std::min<int64_t>(ansekai::worlds::kMaxTotalShapes, static_cast<int64_t>(sysconf(_SC_PHYS_PAGES)) * sysconf(_SC_PAGESIZE) / 4);

        return limit;
    }

    // Bytes the versions of a game take here, those rooms hold and those that are kept
    std::size_t memory_of(const Cache &shapes, const std::string &game_id)
    {
        std::size_t bytes = 0;

        for (const auto &[key, made] : shapes.made)
        {
            if (auto alive = key.starts_with(game_id + "/") ? made.lock() : nullptr)
            {
                bytes += alive->bytes;
            }
        }

        return bytes;
    }

    // Keep a new version, the mutex is held. What no room holds goes first, a game that still has too much or a machine without room gets a reason
    std::optional<std::string> keep(Cache &shapes, const std::string &game_id, const std::string &key, const std::shared_ptr<const Built> &built)
    {
        std::erase_if(shapes.made, [](const auto &entry) { return entry.second.expired(); });

        if (memory_of(shapes, game_id) + built->bytes > ansekai::worlds::kMaxShapeMemory)
        {
            std::erase_if(shapes.kept, [&game_id](const auto &kept) { return kept.first == game_id; });

            if (memory_of(shapes, game_id) + built->bytes > ansekai::worlds::kMaxShapeMemory)
            {
                return std::format("the worlds of the open rooms take more than {} MB on this server", ansekai::worlds::kMaxShapeMemory >> 20);
            }
        }

        while (!shapes.kept.empty() && (shapes.kept.size() >= ansekai::worlds::kKeptBuilt || ansekai::worlds::total_memory() > total_limit()))
        {
            shapes.kept.pop_front();
        }

        if (ansekai::worlds::total_memory() > total_limit())
        {
            return "this server has no memory left for worlds";
        }

        shapes.made[key] = built;
        shapes.kept.emplace_back(game_id, built);

        return std::nullopt;
    }
} // namespace

/**
 * Make the shapes of a checked world
 */
Made ansekai::worlds::build(const World &world)
{
    static std::counting_semaphore<kBuildsAtOnce> building(kBuildsAtOnce);

    building.acquire();

    std::unique_ptr<std::counting_semaphore<kBuildsAtOnce>, void (*)(std::counting_semaphore<kBuildsAtOnce> *)> done(&building, [](auto *place) { place->release(); });
    ansekai::plugins::physics::Paying paying(worlds_host());

    try
    {
        return make(world);
    }
    catch (const std::bad_alloc &)
    {
        return std::unexpected("its shapes don't fit in memory");
    }
}

/**
 * The shapes of a version of a game on this server
 */
Made ansekai::worlds::shared(const std::string &game_id, const std::string &hash, const Fetch &fetch)
{
    std::string key = game_id + "/" + hash;
    Cache &shapes = cache();
    std::promise<Made> promise;
    std::shared_future<Made> waiting;

    {
        std::scoped_lock lock(shapes.mutex);

        if (auto found = shapes.made.find(key); found != shapes.made.end())
        {
            if (auto alive = found->second.lock())
            {
                return alive;
            }
        }

        if (auto found = shapes.making.find(key); found != shapes.making.end())
        {
            waiting = found->second;
        }
        else
        {
            shapes.making.emplace(key, promise.get_future().share());
        }
    }

    if (waiting.valid())
    {
        return waiting.get();
    }

    Made result = std::unexpected(std::string("the file of the world is missing"));

    // Whatever happens, the rooms that wait for this build get an answer
    try
    {
        // A file is checked at its upload, a file that changed on the disk since isn't the same hash
        auto bytes = fetch ? fetch() : ansekai::storage::get_object(object_name(game_id, hash), kMaxFileSize);

        if (bytes && ansekai::auth::sha256_hex(*bytes) == hash)
        {
            auto world = parse(*bytes);

            result = world ? build(*world) : Made(std::unexpected(world.error()));
        }
    }
    catch (const std::exception &error)
    {
        result = std::unexpected(std::string("the world couldn't be read: ") + error.what());
    }

    {
        std::scoped_lock lock(shapes.mutex);

        if (result)
        {
            if (auto refused = keep(shapes, game_id, key, *result))
            {
                result = std::unexpected(*refused);
            }
        }

        shapes.making.erase(key);
    }

    promise.set_value(result);

    return result;
}

/**
 * Bytes the shapes take
 */
std::size_t ansekai::worlds::memory(const Built &built)
{
    return built.bytes;
}

/**
 * Bodies that adding the world makes
 */
std::size_t ansekai::worlds::body_count(const Built &built)
{
    return built.parts.size();
}

/**
 * Add the world to a system as still bodies
 */
void ansekai::worlds::add_bodies(JPH::PhysicsSystem &system, const Built &built, uint16_t layer)
{
    JPH::BodyInterface &bodies = system.GetBodyInterfaceNoLock();

    for (const Built::Part &part : built.parts)
    {
        JPH::BodyCreationSettings settings(part.shape, JPH::RVec3(part.position), part.rotation, JPH::EMotionType::Static, layer);

        settings.mFriction = part.friction;
        settings.mRestitution = part.restitution;
        bodies.CreateAndAddBody(settings, JPH::EActivation::DontActivate);
    }
}

/**
 * The objects of the world that move
 */
const std::vector<ansekai::worlds::MovingObject> &ansekai::worlds::moving_objects(const Built &built)
{
    return built.moving;
}

/**
 * Add the objects that move to a system
 */
std::vector<uint32_t> ansekai::worlds::add_objects(JPH::PhysicsSystem &system, const Built &built, uint16_t layer)
{
    JPH::BodyInterface &bodies = system.GetBodyInterfaceNoLock();
    std::vector<uint32_t> ids;

    for (std::size_t index = 0; index < built.objects.size(); index++)
    {
        const Built::Object &object = built.objects[index];
        bool kinematic = built.moving[index].motion == Motion::Kinematic;
        JPH::BodyCreationSettings settings(object.shape, JPH::RVec3(object.position), object.rotation, kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic,
                                           layer);

        settings.mFriction = object.friction;
        settings.mRestitution = object.restitution;
        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = object.mass;

        // A ball every player kicks moves fast, it must not go through a thin wall between two steps
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;

        JPH::BodyID id = bodies.CreateAndAddBody(settings, JPH::EActivation::Activate);

        ids.push_back(id.GetIndexAndSequenceNumber());
    }

    return ids;
}

/**
 * Bytes the shapes of every world take now
 */
int64_t ansekai::worlds::total_memory()
{
    return worlds_host().bytes;
}
