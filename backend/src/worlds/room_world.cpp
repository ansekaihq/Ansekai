#include "ansekai/worlds/room_world.hpp"

#include "ansekai/plugins/physics.hpp"

// Jolt.h comes first, every other header of Jolt needs it
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>

/**
 * Usings
 */
using ansekai::plugins::physics::Paying;
using ansekai::worlds::CastShape;
using ansekai::worlds::Hit;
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
} // namespace

// The host comes first so it goes last: every block of the system says it paid, the system frees them before the host is gone
struct RoomWorld::State
{
    ansekai::plugins::physics::Host host;
    std::shared_ptr<const ansekai::worlds::Built> world;
    JPH::PhysicsSystem system;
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
 * The first thing a moved shape hits
 */
std::optional<Hit> RoomWorld::cast(const CastShape &shape, std::array<float, 3> from, std::array<float, 3> to, std::array<float, 4> rotation) const
{
    Paying paying(state_->host);
    JPH::Ref<JPH::Shape> moved = shape_of(shape);
    JPH::Quat turn = JPH::Quat(rotation[0], rotation[1], rotation[2], rotation[3]).Normalized();
    JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(moved, JPH::Vec3::sOne(), JPH::RMat44::sRotationTranslation(turn, JPH::RVec3(vec(from))), vec(to) - vec(from));
    JPH::ShapeCastSettings settings;

    // A wall of one side counts from both, and a shape that starts inside something says how deep
    settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
    settings.mReturnDeepestPoint = true;

    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;

    state_->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector);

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
 * Bytes of the system of this room
 */
std::size_t RoomWorld::memory() const
{
    return static_cast<std::size_t>(std::max<int64_t>(state_->host.bytes, 0));
}
