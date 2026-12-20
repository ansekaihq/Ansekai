#include "ansekai/worlds/room_world.hpp"

#include "ansekai/plugins/physics.hpp"

// Jolt.h comes first, every other header of Jolt needs it
#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

/**
 * Usings
 */
using ansekai::plugins::physics::Paying;
using ansekai::worlds::CastShape;
using ansekai::worlds::Motion;
using ansekai::worlds::Hit;
using ansekai::worlds::ObjectState;
using ansekai::worlds::RoomWorld;

/**
 * Constants
 */
constexpr JPH::ObjectLayer kStill = 0;
constexpr JPH::ObjectLayer kMoving = 1;
constexpr JPH::BroadPhaseLayer kStillLayer(0);
constexpr JPH::BroadPhaseLayer kMovingLayer(1);
constexpr JPH::uint kMovingBodies = 256; // Room for the objects that move in the world
constexpr JPH::uint kMinPairs = 64;
constexpr float kStepLength = 1.0f / 60.0f; // A step longer than this is cut into collision steps
constexpr int kMaxCollisionSteps = 4;

namespace
{
    // What never moves doesn't collide with itself, like the worlds of Luau
    class Layers final : public JPH::BroadPhaseLayerInterface
    {
    public:
        JPH::uint GetNumBroadPhaseLayers() const override
        {
            return 2;
        }

        JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
        {
            return layer == kStill ? kStillLayer : kMovingLayer;
        }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
        const char *GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override
        {
            return layer == kStillLayer ? "still" : "moving";
        }
#endif
    };

    class LayerVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter
    {
    public:
        bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad) const override
        {
            return layer == kMoving || broad == kMovingLayer;
        }
    };

    class LayerPairs final : public JPH::ObjectLayerPairFilter
    {
    public:
        bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override
        {
            return first == kMoving || second == kMoving;
        }
    };

    const Layers layers;
    const LayerVsBroadPhase layer_vs_broad_phase;
    const LayerPairs layer_pairs;

    JPH::Vec3 vec(const std::array<float, 3> &value)
    {
        return {value[0], value[1], value[2]};
    }

    std::array<float, 3> array_of(JPH::Vec3 value)
    {
        return {value.GetX(), value.GetY(), value.GetZ()};
    }

    JPH::Quat quat(const std::array<float, 4> &value)
    {
        JPH::Quat turn(value[0], value[1], value[2], value[3]);

        return turn.LengthSq() > 1.0e-6f ? turn.Normalized() : JPH::Quat::sIdentity();
    }

    JPH::Ref<JPH::Shape> shape_of(const CastShape &shape)
    {
        switch (shape.kind)
        {
        case CastShape::Kind::Box:
        {
            JPH::Vec3 half = vec(shape.half_extents);

            return JPH::BoxShapeSettings(half, std::min(JPH::cDefaultConvexRadius, half.ReduceMin() * 0.5f)).Create().Get();
        }
        case CastShape::Kind::Capsule:
            return JPH::CapsuleShapeSettings(shape.half_height, shape.radius).Create().Get();
        case CastShape::Kind::Sphere:
            break;
        }

        return JPH::SphereShapeSettings(shape.radius).Create().Get();
    }
    // The still bodies of the world and some objects, by their bodies
    class Walls final : public JPH::BodyFilter
    {
    public:
        explicit Walls(std::vector<JPH::BodyID> objects) : objects_(std::move(objects))
        {
        }

        bool ShouldCollideLocked(const JPH::Body &body) const override
        {
            return body.GetObjectLayer() == kStill || std::ranges::find(objects_, body.GetID()) != objects_.end();
        }

    private:
        std::vector<JPH::BodyID> objects_;
    };
} // namespace

// The host comes first so it goes last: every block of the system says it paid, the system frees them before the host is gone
struct RoomWorld::State
{
    // Where a kinematic object goes and how long it has left to get there
    struct Glide
    {
        JPH::RVec3 position;
        JPH::Quat rotation;
        double left = 0;
    };

    // The body of an object of a player and where the room last accepted it
    struct Player
    {
        JPH::BodyID body;
        JPH::RVec3 position;
        JPH::Quat rotation;
    };

    ansekai::plugins::physics::Host host;
    std::shared_ptr<const ansekai::worlds::Built> world;
    JPH::PhysicsSystem system;
    JPH::TempAllocatorMalloc temporary;
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    std::vector<JPH::BodyID> objects; // In the order of the file
    std::map<std::size_t, Glide> glides;
    std::map<uint32_t, Player> players;
    std::map<std::size_t, Player> held; // Objects of the world a player holds, by index, where the room accepted them

    // Cast a shape at a place, every body or the walls
    std::optional<Hit> cast(const JPH::Shape *moved, std::array<float, 3> from, std::array<float, 3> to, JPH::Quat turn, const JPH::BodyFilter &filter);
};

/**
 * Make the system of a room with its world
 */
RoomWorld::RoomWorld(std::shared_ptr<const Built> world) : state_(std::make_unique<State>())
{
    ansekai::plugins::physics::start();

    Paying paying(state_->host);
    auto bodies = static_cast<JPH::uint>(body_count(*world)) + kMovingBodies;
    JPH::uint pairs = std::max(bodies * 2, kMinPairs);

    state_->world = std::move(world);
    state_->system.Init(bodies, 0, pairs, pairs, layers, layer_vs_broad_phase, layer_pairs);
    add_bodies(state_->system, *state_->world, kStill);

    for (uint32_t id : add_objects(state_->system, *state_->world, kMoving))
    {
        state_->objects.push_back(JPH::BodyID(id));
    }

    state_->system.OptimizeBroadPhase();
}

/**
 * Destructor
 */
RoomWorld::~RoomWorld()
{
    Paying paying(state_->host);

    state_.reset();
}

/**
 * The first thing a ray hits
 */
std::optional<Hit> RoomWorld::raycast(std::array<float, 3> from, std::array<float, 3> to) const
{
    Paying paying(state_->host);
    JPH::RRayCast ray{JPH::RVec3(vec(from)), vec(to) - vec(from)};
    JPH::RayCastResult result;

    if (!state_->system.GetNarrowPhaseQuery().CastRay(ray, result))
    {
        return std::nullopt;
    }

    JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
    Hit hit{.point = array_of(JPH::Vec3(point)), .fraction = result.mFraction};
    JPH::BodyLockRead lock(state_->system.GetBodyLockInterfaceNoLock(), result.mBodyID);

    if (lock.Succeeded())
    {
        hit.normal = array_of(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));
    }

    return hit;
}

/**
 * Cast a shape at a place
 */
std::optional<Hit> RoomWorld::State::cast(const JPH::Shape *moved, std::array<float, 3> from, std::array<float, 3> to, JPH::Quat turn, const JPH::BodyFilter &filter)
{
    JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(moved, JPH::Vec3::sOne(), JPH::RMat44::sRotationTranslation(turn, JPH::RVec3(vec(from))), vec(to) - vec(from));
    JPH::ShapeCastSettings settings;

    // A wall of one side counts from both, and a shape that starts inside something says how deep
    settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
    settings.mReturnDeepestPoint = true;

    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;

    system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector, {}, {}, filter);

    if (!collector.HadHit())
    {
        return std::nullopt;
    }

    const JPH::ShapeCastResult &result = collector.mHit;
    JPH::Vec3 axis = result.mPenetrationAxis;

    return Hit{.point = array_of(JPH::Vec3(result.mContactPointOn2)),
               .normal = axis.LengthSq() > 1.0e-12f ? array_of(-axis.Normalized()) : std::array<float, 3>{0, 0, 0},
               .fraction = result.mFraction,
               .depth = std::max(result.mPenetrationDepth, 0.0f)};
}

/**
 * The first thing a moved shape hits
 */
std::optional<Hit> RoomWorld::cast(const CastShape &shape, std::array<float, 3> from, std::array<float, 3> to, std::array<float, 4> rotation,
                                   const std::vector<std::size_t> *walls) const
{
    Paying paying(state_->host);
    JPH::Ref<JPH::Shape> moved = shape_of(shape);

    if (walls == nullptr)
    {
        return state_->cast(moved.GetPtr(), from, to, quat(rotation), JPH::BodyFilter());
    }

    std::vector<JPH::BodyID> objects;

    for (std::size_t index : *walls)
    {
        objects.push_back(state_->objects[index]);
    }

    return state_->cast(moved.GetPtr(), from, to, quat(rotation), Walls(std::move(objects)));
}

/**
 * The same with the shape of an object of the world
 */
std::optional<Hit> RoomWorld::cast_object(std::size_t index, std::array<float, 3> from, std::array<float, 3> to, std::array<float, 4> rotation,
                                          const std::vector<std::size_t> &walls) const
{
    Paying paying(state_->host);
    JPH::RefConst<JPH::Shape> shape = state_->system.GetBodyInterfaceNoLock().GetShape(state_->objects[index]);
    std::vector<JPH::BodyID> objects;

    for (std::size_t wall : walls)
    {
        if (wall != index)
        {
            objects.push_back(state_->objects[wall]);
        }
    }

    return state_->cast(shape.GetPtr(), from, to, quat(rotation), Walls(std::move(objects)));
}

/**
 * The objects of players that touch an object of the world
 */
std::vector<uint32_t> RoomWorld::touching(std::size_t index, float margin) const
{
    Paying paying(state_->host);
    const JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();
    JPH::BodyID id = state_->objects[index];
    JPH::RefConst<JPH::Shape> shape = bodies.GetShape(id);
    JPH::CollideShapeSettings settings;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    std::vector<uint32_t> found;

    settings.mMaxSeparationDistance = margin;
    state_->system.GetNarrowPhaseQuery().CollideShape(shape.GetPtr(), JPH::Vec3::sOne(), bodies.GetCenterOfMassTransform(id), settings, JPH::RVec3::sZero(), collector);

    for (const auto &hit : collector.mHits)
    {
        for (const auto &[object, player] : state_->players)
        {
            if (player.body == hit.mBodyID2 && std::ranges::find(found, object) == found.end())
            {
                found.push_back(object);
            }
        }
    }

    return found;
}

/**
 * A player holds an object, then lets it go
 */
void RoomWorld::hold(std::size_t index, std::array<float, 3> position, std::array<float, 4> rotation)
{
    Paying paying(state_->host);
    JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();

    if (!state_->held.contains(index))
    {
        state_->glides.erase(index);
        bodies.SetMotionType(state_->objects[index], JPH::EMotionType::Kinematic, JPH::EActivation::Activate);
    }

    state_->held[index] = {state_->objects[index], JPH::RVec3(vec(position)), quat(rotation)};
}

void RoomWorld::let_go(std::size_t index, std::array<float, 3> velocity)
{
    Paying paying(state_->host);
    JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();

    if (state_->held.erase(index) == 0)
    {
        return;
    }

    if (!kinematic(index))
    {
        bodies.SetMotionType(state_->objects[index], JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
    }

    bodies.SetLinearVelocity(state_->objects[index], vec(velocity));
}

/**
 * The objects that move
 */
std::size_t RoomWorld::objects() const
{
    return state_->objects.size();
}

const std::string &RoomWorld::key(std::size_t index) const
{
    return moving_objects(*state_->world)[index].key;
}

bool RoomWorld::kinematic(std::size_t index) const
{
    return moving_objects(*state_->world)[index].motion == Motion::Kinematic;
}

std::optional<std::size_t> RoomWorld::find(const std::string &key) const
{
    const auto &moving = moving_objects(*state_->world);

    for (std::size_t index = 0; index < moving.size(); index++)
    {
        if (moving[index].key == key)
        {
            return index;
        }
    }

    return std::nullopt;
}

ObjectState RoomWorld::state(std::size_t index) const
{
    const JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();
    JPH::BodyID id = state_->objects[index];
    JPH::RVec3 position;
    JPH::Quat rotation;

    bodies.GetPositionAndRotation(id, position, rotation);

    return {.position = array_of(JPH::Vec3(position)),
            .rotation = {rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()},
            .velocity = array_of(bodies.GetLinearVelocity(id)),
            .asleep = !bodies.IsActive(id)};
}

void RoomWorld::place(std::size_t index, std::array<float, 3> position, std::array<float, 4> rotation)
{
    Paying paying(state_->host);

    state_->glides.erase(index);
    state_->system.GetBodyInterfaceNoLock().SetPositionAndRotation(state_->objects[index], JPH::RVec3(vec(position)), quat(rotation), JPH::EActivation::Activate);
}

void RoomWorld::set_velocity(std::size_t index, std::array<float, 3> velocity)
{
    Paying paying(state_->host);
    JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();

    bodies.SetLinearVelocity(state_->objects[index], vec(velocity));
    bodies.ActivateBody(state_->objects[index]);
}

void RoomWorld::add_impulse(std::size_t index, std::array<float, 3> impulse)
{
    Paying paying(state_->host);

    if (!kinematic(index))
    {
        state_->system.GetBodyInterfaceNoLock().AddImpulse(state_->objects[index], vec(impulse));
    }
}

void RoomWorld::move_to(std::size_t index, std::array<float, 3> position, std::array<float, 4> rotation, double seconds)
{
    if (kinematic(index))
    {
        state_->glides[index] = {JPH::RVec3(vec(position)), quat(rotation), std::max(seconds, 1.0 / 240)};
    }
}

/**
 * The object of a player as a kinematic body
 */
void RoomWorld::put_player(uint32_t object, const CastShape &shape, std::array<float, 3> position, std::array<float, 4> rotation)
{
    Paying paying(state_->host);
    JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();
    JPH::Quat turn = shape.kind == CastShape::Kind::Box ? quat(rotation) : JPH::Quat::sIdentity(); // Capsules and spheres stand up like in the check

    if (auto found = state_->players.find(object); found != state_->players.end())
    {
        found->second.position = JPH::RVec3(vec(position));
        found->second.rotation = turn;
        return;
    }

    if (state_->system.GetNumBodies() >= state_->system.GetMaxBodies())
    {
        return;
    }

    JPH::BodyCreationSettings settings(shape_of(shape), JPH::RVec3(vec(position)), turn, JPH::EMotionType::Kinematic, kMoving);
    JPH::BodyID id = bodies.CreateAndAddBody(settings, JPH::EActivation::Activate);

    if (!id.IsInvalid())
    {
        state_->players[object] = {id, JPH::RVec3(vec(position)), turn};
    }
}

void RoomWorld::drop_player(uint32_t object)
{
    Paying paying(state_->host);

    if (auto found = state_->players.find(object); found != state_->players.end())
    {
        JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();

        bodies.RemoveBody(found->second.body);
        bodies.DestroyBody(found->second.body);
        state_->players.erase(found);
    }
}

/**
 * Move time on
 */
void RoomWorld::step(double seconds)
{
    if (seconds <= 0)
    {
        return;
    }

    Paying paying(state_->host);
    JPH::BodyInterface &bodies = state_->system.GetBodyInterfaceNoLock();
    auto length = static_cast<float>(std::min(seconds, 0.25));

    // A kinematic body moved with MoveKinematic gets the speed that takes it there in this step, so it pushes what it meets
    std::vector<JPH::BodyID> arrived;

    for (auto glide = state_->glides.begin(); glide != state_->glides.end();)
    {
        JPH::BodyID id = state_->objects[glide->first];
        JPH::RVec3 position;
        JPH::Quat rotation;
        double share = std::min(1.0, seconds / glide->second.left);

        bodies.GetPositionAndRotation(id, position, rotation);
        bodies.MoveKinematic(id, position + (glide->second.position - position) * static_cast<float>(share), rotation.SLERP(glide->second.rotation, static_cast<float>(share)), length);
        glide->second.left -= seconds;

        if (glide->second.left <= 0)
        {
            arrived.push_back(id);
            glide = state_->glides.erase(glide);
        }
        else
        {
            ++glide;
        }
    }

    for (auto &[object, player] : state_->players)
    {
        bodies.MoveKinematic(player.body, player.position, player.rotation, length);
    }

    for (auto &[index, held] : state_->held)
    {
        bodies.MoveKinematic(held.body, held.position, held.rotation, length);
    }

    int collision_steps = std::clamp(static_cast<int>(std::ceil(length / kStepLength)), 1, kMaxCollisionSteps);

    state_->system.Update(length, collision_steps, &state_->temporary, &state_->jobs);

    // A kinematic body keeps the speed of its last move, one that got there stops
    for (JPH::BodyID id : arrived)
    {
        bodies.SetLinearAndAngularVelocity(id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    }
}

/**
 * Bytes of the system of this room
 */
std::size_t RoomWorld::memory() const
{
    return static_cast<std::size_t>(std::max<int64_t>(state_->host.bytes, 0));
}
