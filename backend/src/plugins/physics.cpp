#include "ansekai/plugins/physics.hpp"

#include "ansekai/plugins/vm.hpp"
#include "ansekai/worlds/room_world.hpp"

// Jolt.h comes first, every other header of Jolt needs it
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::plugins::physics::Host;
using ansekai::plugins::physics::Paying;

/**
 * Constants
 */
constexpr int kWorldTag = 41; // Tags of the userdata, any number below 128 that nothing else uses
constexpr int kBodyTag = 42;
constexpr float kMaxSize = 10000.0f; // Meters, a shape or a place further out is a mistake
constexpr float kStepLength = 1.0f / 60.0f; // A step longer than this is split into collision steps
constexpr std::size_t kMaxContacts = 1024; // Kept for one step, more are dropped
constexpr int kMinPairs = 64;

constexpr JPH::ObjectLayer kStill = 0;
constexpr JPH::ObjectLayer kMoving = 1;
constexpr JPH::BroadPhaseLayer kStillLayer(0);
constexpr JPH::BroadPhaseLayer kMovingLayer(1);

namespace
{
    void *allocate_block(std::size_t size)
    {
        return ansekai::plugins::physics::allocate(size, 16);
    }

    void *reallocate_block(void *block, std::size_t old_size, std::size_t new_size)
    {
        void *moved = allocate_block(new_size);

        if (moved != nullptr && block != nullptr)
        {
            std::memcpy(moved, block, std::min(old_size, new_size));
        }

        ansekai::plugins::physics::release(block);

        return moved;
    }

    // Only two layers: what never moves doesn't collide with itself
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

    // Pairs that touched for the first time in the last step
    class Contacts final : public JPH::ContactListener
    {
    public:
        std::vector<std::pair<JPH::BodyID, JPH::BodyID>> added;

        void OnContactAdded(const JPH::Body &first, const JPH::Body &second, const JPH::ContactManifold &, JPH::ContactSettings &) override
        {
            // One job at a time runs a step, nothing else touches the list meanwhile
            if (added.size() < kMaxContacts)
            {
                added.emplace_back(first.GetID(), second.GetID());
            }
        }
    };

    struct World
    {
        Host *host;
        JPH::TempAllocatorMalloc temporary;
        JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
        Contacts contacts;
        std::vector<std::pair<JPH::BodyID, JPH::BodyID>> last_contacts;
        JPH::PhysicsSystem system; // Last, so it goes first and the listener is still there while it stops

        explicit World(Host &owner) : host(&owner)
        {
        }

        ~World()
        {
            host->worlds--;
        }

        World(const World &) = delete;
        World &operator=(const World &) = delete;
    };

    // What a userdata of Luau holds, a body keeps its world alive
    struct WorldHandle
    {
        std::shared_ptr<World> world;
    };

    struct BodyHandle
    {
        std::shared_ptr<World> world;
        JPH::BodyID id;
    };

    void start_jolt()
    {
        static std::once_flag once;

        std::call_once(once, []
        {
            JPH::Allocate = allocate_block;
            JPH::Reallocate = reallocate_block;
            JPH::Free = ansekai::plugins::physics::release;
            JPH::AlignedAllocate = ansekai::plugins::physics::allocate;
            JPH::AlignedFree = ansekai::plugins::physics::release;

            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();
        });
    }

    Host &host_of(lua_State *state)
    {
        return *static_cast<Host *>(lua_tolightuserdata(state, lua_upvalueindex(1)));
    }

    // Physics shares the memory of the machine, a call that would add more stops before
    void check_room(lua_State *state, Host &host)
    {
        if (*host.lua_memory + static_cast<std::size_t>(std::max<int64_t>(host.bytes, 0)) >= *host.max_memory)
        {
            luaL_errorL(state, "physics ran out of memory");
        }
    }

    float finite(lua_State *state, double value, const char *what)
    {
        if (!std::isfinite(value) || std::abs(value) > kMaxSize)
        {
            luaL_errorL(state, "%s must be a number between -%g and %g", what, static_cast<double>(kMaxSize), static_cast<double>(kMaxSize));
        }

        return static_cast<float>(value);
    }

    // A vector of Luau, or a table with x, y and z or with three numbers
    JPH::Vec3 read_vector(lua_State *state, int index, const char *what)
    {
        index = lua_absindex(state, index);

        if (const float *vector = lua_tovector(state, index))
        {
            return {finite(state, vector[0], what), finite(state, vector[1], what), finite(state, vector[2], what)};
        }

        if (!lua_istable(state, index))
        {
            luaL_errorL(state, "%s must be a vector", what);
        }

        double values[3] = {0, 0, 0};
        const char *names[3] = {"x", "y", "z"};

        for (int axis = 0; axis < 3; axis++)
        {
            // Raw, so no __index of the caller runs here: it could remove the body or the world that was checked before this
            lua_rawgetfield(state, index, names[axis]);

            if (lua_isnil(state, -1))
            {
                lua_pop(state, 1);
                lua_rawgeti(state, index, axis + 1);
            }

            if (!lua_isnumber(state, -1))
            {
                luaL_errorL(state, "%s must be a vector", what);
            }

            values[axis] = lua_tonumber(state, -1);
            lua_pop(state, 1);
        }

        return {finite(state, values[0], what), finite(state, values[1], what), finite(state, values[2], what)};
    }

    void push_vector(lua_State *state, JPH::Vec3 vector)
    {
        lua_pushvector(state, vector.GetX(), vector.GetY(), vector.GetZ());
    }

    // An option of a table, empty when it isn't there
    bool has_option(lua_State *state, int options, const char *name)
    {
        if (lua_isnoneornil(state, options))
        {
            return false;
        }

        // Raw like a vector, an option of a metatable would be code that runs in the middle of a call
        if (!lua_istable(state, options))
        {
            luaL_errorL(state, "options must be a table");
        }

        lua_rawgetfield(state, options, name);

        if (lua_isnil(state, -1))
        {
            lua_pop(state, 1);
            return false;
        }

        return true;
    }

    JPH::Vec3 vector_option(lua_State *state, int options, const char *name, JPH::Vec3 fallback)
    {
        if (!has_option(state, options, name))
        {
            return fallback;
        }

        JPH::Vec3 value = read_vector(state, -1, name);

        lua_pop(state, 1);

        return value;
    }

    double number_option(lua_State *state, int options, const char *name, double fallback, double low, double high)
    {
        if (!has_option(state, options, name))
        {
            return fallback;
        }

        if (!lua_isnumber(state, -1))
        {
            luaL_errorL(state, "%s must be a number", name);
        }

        double value = lua_tonumber(state, -1);

        lua_pop(state, 1);

        if (!std::isfinite(value) || value < low || value > high)
        {
            luaL_errorL(state, "%s must be between %g and %g", name, low, high);
        }

        return value;
    }

    bool flag_option(lua_State *state, int options, const char *name)
    {
        if (!has_option(state, options, name))
        {
            return false;
        }

        bool value = lua_toboolean(state, -1) != 0;

        lua_pop(state, 1);

        return value;
    }

    JPH::EMotionType motion_option(lua_State *state, int options)
    {
        if (!has_option(state, options, "motion"))
        {
            return JPH::EMotionType::Dynamic;
        }

        const char *motion = lua_tostring(state, -1);
        std::string_view name = motion != nullptr ? motion : "";

        lua_pop(state, 1);

        if (name == "dynamic")
        {
            return JPH::EMotionType::Dynamic;
        }

        if (name == "static")
        {
            return JPH::EMotionType::Static;
        }

        if (name == "kinematic")
        {
            return JPH::EMotionType::Kinematic;
        }

        luaL_errorL(state, "motion is \"dynamic\", \"static\" or \"kinematic\"");
    }

    World &world_at(lua_State *state, int index)
    {
        auto *handle = static_cast<WorldHandle *>(lua_touserdatatagged(state, index, kWorldTag));

        if (handle == nullptr)
        {
            luaL_typeerrorL(state, index, "world");
        }

        return *handle->world;
    }

    BodyHandle &body_at(lua_State *state, int index)
    {
        auto *handle = static_cast<BodyHandle *>(lua_touserdatatagged(state, index, kBodyTag));

        if (handle == nullptr)
        {
            luaL_typeerrorL(state, index, "body");
        }

        return *handle;
    }

    // A body that was removed answers nothing
    BodyHandle &live_body(lua_State *state, int index)
    {
        BodyHandle &body = body_at(state, index);

        if (!body.world->system.GetBodyInterface().IsAdded(body.id))
        {
            luaL_errorL(state, "this body was removed");
        }

        return body;
    }

    void push_body(lua_State *state, const std::shared_ptr<World> &world, JPH::BodyID id)
    {
        void *memory = lua_newuserdatataggedwithmetatable(state, sizeof(BodyHandle), kBodyTag);

        new (memory) BodyHandle{world, id};
    }

    std::shared_ptr<World> shared_world(lua_State *state, int index)
    {
        auto *handle = static_cast<WorldHandle *>(lua_touserdatatagged(state, index, kWorldTag));

        if (handle == nullptr)
        {
            luaL_typeerrorL(state, index, "world");
        }

        return handle->world;
    }

    int make_world(lua_State *state)
    {
        Host &host = host_of(state);
        Paying paying(host);

        check_room(state, host);

        if (host.worlds >= ansekai::plugins::physics::kMaxWorlds)
        {
            luaL_errorL(state, "a machine has at most %d worlds", ansekai::plugins::physics::kMaxWorlds);
        }

        int bodies = static_cast<int>(number_option(state, 1, "maxBodies", ansekai::plugins::physics::kDefaultBodies, 1, ansekai::plugins::physics::kMaxBodies));
        JPH::Vec3 gravity = vector_option(state, 1, "gravity", JPH::Vec3(0, -9.81f, 0));

        auto world = std::make_shared<World>(host);

        host.worlds++;
        // Jolt keeps hash maps of pairs, they need some room even for a tiny world
        auto pairs = static_cast<JPH::uint>(std::max(bodies * 2, kMinPairs));

        world->system.Init(static_cast<JPH::uint>(bodies), 0, pairs, pairs, layers, layer_vs_broad_phase, layer_pairs);
        world->system.SetGravity(gravity);
        world->system.SetContactListener(&world->contacts);

        void *memory = lua_newuserdatataggedwithmetatable(state, sizeof(WorldHandle), kWorldTag);

        new (memory) WorldHandle{std::move(world)};

        return 1;
    }

    // Every shape takes the same options for where it is and how it moves
    int add_body(lua_State *state, const JPH::ShapeSettings &shape_settings)
    {
        std::shared_ptr<World> world = shared_world(state, 1);
        Host &host = *world->host;
        Paying paying(host);

        check_room(state, host);

        JPH::ShapeSettings::ShapeResult shape = shape_settings.Create();

        if (shape.HasError())
        {
            luaL_errorL(state, "this shape can't be made: %s", shape.GetError().c_str());
        }

        JPH::EMotionType motion = motion_option(state, 2);
        JPH::Vec3 position = vector_option(state, 2, "position", JPH::Vec3::sZero());
        JPH::Vec3 angles = vector_option(state, 2, "rotation", JPH::Vec3::sZero());
        JPH::BodyCreationSettings settings(shape.Get(), JPH::RVec3(position), JPH::Quat::sEulerAngles(angles), motion, motion == JPH::EMotionType::Static ? kStill : kMoving);

        settings.mFriction = static_cast<float>(number_option(state, 2, "friction", 0.2, 0, 10));
        settings.mRestitution = static_cast<float>(number_option(state, 2, "restitution", 0, 0, 1));
        settings.mIsSensor = flag_option(state, 2, "sensor");
        settings.mLinearVelocity = vector_option(state, 2, "velocity", JPH::Vec3::sZero());

        if (has_option(state, 2, "mass"))
        {
            lua_pop(state, 1);
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = static_cast<float>(number_option(state, 2, "mass", 1, 0.001, 1e6));
        }

        JPH::BodyID id = world->system.GetBodyInterface().CreateAndAddBody(settings, motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);

        if (id.IsInvalid())
        {
            luaL_errorL(state, "this world is full, ask for more with maxBodies");
        }

        push_body(state, world, id);

        return 1;
    }

    float size_of(lua_State *state, double value, const char *what)
    {
        if (!std::isfinite(value) || value <= 0.001 || value > kMaxSize)
        {
            luaL_errorL(state, "%s must be between 0.001 and %g", what, static_cast<double>(kMaxSize));
        }

        return static_cast<float>(value);
    }

    int add_box(lua_State *state)
    {
        luaL_checktype(state, 2, LUA_TTABLE);

        JPH::Vec3 size = vector_option(state, 2, "size", JPH::Vec3::sReplicate(1));
        JPH::Vec3 half(size_of(state, size.GetX(), "size") / 2, size_of(state, size.GetY(), "size") / 2, size_of(state, size.GetZ(), "size") / 2);

        // The rounded edge can't be larger than the box
        return add_body(state, JPH::BoxShapeSettings(half, std::min(JPH::cDefaultConvexRadius, half.ReduceMin() * 0.5f)));
    }

    int add_sphere(lua_State *state)
    {
        luaL_checktype(state, 2, LUA_TTABLE);

        return add_body(state, JPH::SphereShapeSettings(size_of(state, number_option(state, 2, "radius", 0.5, 0, kMaxSize), "radius")));
    }

    int add_capsule(lua_State *state)
    {
        luaL_checktype(state, 2, LUA_TTABLE);

        float radius = size_of(state, number_option(state, 2, "radius", 0.5, 0, kMaxSize), "radius");
        float height = size_of(state, number_option(state, 2, "height", 1, 0, kMaxSize), "height");

        // Jolt counts half of the straight part, the height here is the whole straight part
        return add_body(state, JPH::CapsuleShapeSettings(height / 2, radius));
    }

    int step_world(lua_State *state)
    {
        World &world = world_at(state, 1);
        Paying paying(*world.host);
        double seconds = luaL_checknumber(state, 2);

        if (!std::isfinite(seconds) || seconds <= 0)
        {
            luaL_errorL(state, "seconds must be more than zero");
        }

        seconds = std::min(seconds, ansekai::plugins::physics::kMaxStepSeconds);

        int collision_steps = std::clamp(static_cast<int>(std::ceil(seconds / kStepLength)), 1, ansekai::plugins::physics::kMaxCollisionSteps);

        world.contacts.added.clear();
        world.system.Update(static_cast<float>(seconds), collision_steps, &world.temporary, &world.jobs);
        world.last_contacts = std::move(world.contacts.added);
        world.contacts.added = {};

        return 0;
    }

    int cast_ray(lua_State *state)
    {
        std::shared_ptr<World> world = shared_world(state, 1);
        Paying paying(*world->host);
        JPH::Vec3 from = read_vector(state, 2, "from");
        JPH::Vec3 to = read_vector(state, 3, "to");
        JPH::RRayCast ray{JPH::RVec3(from), to - from};
        JPH::RayCastResult hit;

        if (!world->system.GetNarrowPhaseQuery().CastRay(ray, hit))
        {
            lua_pushnil(state);
            return 1;
        }

        JPH::RVec3 point = ray.GetPointOnRay(hit.mFraction);
        JPH::Vec3 normal = JPH::Vec3::sZero();

        {
            JPH::BodyLockRead lock(world->system.GetBodyLockInterface(), hit.mBodyID);

            if (lock.Succeeded())
            {
                normal = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point);
            }
        }

        lua_createtable(state, 0, 4);
        push_body(state, world, hit.mBodyID);
        lua_setfield(state, -2, "body");
        push_vector(state, JPH::Vec3(point));
        lua_setfield(state, -2, "point");
        push_vector(state, normal);
        lua_setfield(state, -2, "normal");
        lua_pushnumber(state, hit.mFraction);
        lua_setfield(state, -2, "fraction");

        return 1;
    }

    // The shape a cast moves, read like the shape of a body: { shape = "box", size = ... }, "sphere" with radius or "capsule" with radius and height
    ansekai::worlds::CastShape read_cast_shape(lua_State *state, int options)
    {
        luaL_checktype(state, options, LUA_TTABLE);
        lua_rawgetfield(state, options, "shape");

        std::string kind = lua_isstring(state, -1) ? lua_tostring(state, -1) : "";
        ansekai::worlds::CastShape shape;

        lua_pop(state, 1);

        if (kind == "box")
        {
            JPH::Vec3 size = vector_option(state, options, "size", JPH::Vec3::sReplicate(1));

            shape.kind = ansekai::worlds::CastShape::Kind::Box;
            shape.half_extents = {size_of(state, size.GetX(), "size") / 2, size_of(state, size.GetY(), "size") / 2, size_of(state, size.GetZ(), "size") / 2};
        }
        else if (kind == "sphere")
        {
            shape.radius = size_of(state, number_option(state, options, "radius", 0.5, 0, kMaxSize), "radius");
        }
        else if (kind == "capsule")
        {
            shape.kind = ansekai::worlds::CastShape::Kind::Capsule;
            shape.radius = size_of(state, number_option(state, options, "radius", 0.5, 0, kMaxSize), "radius");
            shape.half_height = size_of(state, number_option(state, options, "height", 1, 0, kMaxSize), "height") / 2; // Jolt counts half of the straight part
        }
        else
        {
            luaL_errorL(state, "shape is \"box\", \"sphere\" or \"capsule\"");
        }

        return shape;
    }

    JPH::Ref<JPH::Shape> cast_shape_of(lua_State *state, int options)
    {
        ansekai::worlds::CastShape shape = read_cast_shape(state, options);
        JPH::ShapeSettings::ShapeResult made;

        switch (shape.kind)
        {
        case ansekai::worlds::CastShape::Kind::Box:
        {
            JPH::Vec3 half(shape.half_extents[0], shape.half_extents[1], shape.half_extents[2]);

            made = JPH::BoxShapeSettings(half, std::min(JPH::cDefaultConvexRadius, half.ReduceMin() * 0.5f)).Create();
            break;
        }
        case ansekai::worlds::CastShape::Kind::Capsule:
            made = JPH::CapsuleShapeSettings(shape.half_height, shape.radius).Create();
            break;
        case ansekai::worlds::CastShape::Kind::Sphere:
            made = JPH::SphereShapeSettings(shape.radius).Create();
            break;
        }

        if (made.HasError())
        {
            luaL_errorL(state, "the shape can't be made");
        }

        return made.Get();
    }

    ansekai::worlds::RoomWorld &room_world_of(lua_State *state)
    {
        auto *room = static_cast<ansekai::plugins::RoomLink *>(lua_tolightuserdata(state, lua_upvalueindex(1)));
        ansekai::worlds::RoomWorld *world = room->room_world();

        if (world == nullptr)
        {
            luaL_errorL(state, "the room has no world");
        }

        return *world;
    }

    std::array<float, 3> array_of(JPH::Vec3 value)
    {
        return {value.GetX(), value.GetY(), value.GetZ()};
    }

    int push_world_hit(lua_State *state, const std::optional<ansekai::worlds::Hit> &hit)
    {
        if (!hit)
        {
            lua_pushnil(state);
            return 1;
        }

        lua_createtable(state, 0, 4);
        push_vector(state, JPH::Vec3(hit->point[0], hit->point[1], hit->point[2]));
        lua_setfield(state, -2, "point");
        push_vector(state, JPH::Vec3(hit->normal[0], hit->normal[1], hit->normal[2]));
        lua_setfield(state, -2, "normal");
        lua_pushnumber(state, hit->fraction);
        lua_setfield(state, -2, "fraction");
        lua_pushnumber(state, hit->depth);
        lua_setfield(state, -2, "depth");

        return 1;
    }

    // ansekai.room.world:raycast(from, to)
    int room_world_raycast(lua_State *state)
    {
        ansekai::worlds::RoomWorld &world = room_world_of(state);

        return push_world_hit(state, world.raycast(array_of(read_vector(state, 2, "from")), array_of(read_vector(state, 3, "to"))));
    }

    // ansekai.room.world:castShape(shape, from, to)
    int room_world_cast(lua_State *state)
    {
        ansekai::worlds::RoomWorld &world = room_world_of(state);
        ansekai::worlds::CastShape shape = read_cast_shape(state, 2);
        JPH::Quat rotation = JPH::Quat::sEulerAngles(vector_option(state, 2, "rotation", JPH::Vec3::sZero()));

        return push_world_hit(state, world.cast(shape, array_of(read_vector(state, 3, "from")), array_of(read_vector(state, 4, "to")),
                                                {rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()}));
    }

    // An object of the world that moves, a handle of the code keeps the room and the index of the object as its upvalues
    std::size_t room_object_index(lua_State *state)
    {
        return static_cast<std::size_t>(lua_tointeger(state, lua_upvalueindex(2)));
    }

    JPH::Vec3 vec_of(const std::array<float, 3> &value)
    {
        return {value[0], value[1], value[2]};
    }

    // Rotations of the code are angles in radians around x, y and z, like those of its own worlds
    std::array<float, 4> turn_of(JPH::Vec3 angles)
    {
        JPH::Quat turn = JPH::Quat::sEulerAngles(angles);

        return {turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW()};
    }

    JPH::Vec3 angles_of(const std::array<float, 4> &rotation)
    {
        return JPH::Quat(rotation[0], rotation[1], rotation[2], rotation[3]).GetEulerAngles();
    }

    int room_object_position(lua_State *state)
    {
        push_vector(state, vec_of(room_world_of(state).state(room_object_index(state)).position));
        return 1;
    }

    int room_object_rotation(lua_State *state)
    {
        push_vector(state, angles_of(room_world_of(state).state(room_object_index(state)).rotation));
        return 1;
    }

    int room_object_velocity(lua_State *state)
    {
        push_vector(state, vec_of(room_world_of(state).state(room_object_index(state)).velocity));
        return 1;
    }

    // The code moves an object of the world: a player that holds it lets go first, the code wins over its moves
    ansekai::worlds::RoomWorld &room_world_taken(lua_State *state)
    {
        static_cast<ansekai::plugins::RoomLink *>(lua_tolightuserdata(state, lua_upvalueindex(1)))->room_object_reclaim(room_object_index(state));

        return room_world_of(state);
    }

    int room_object_set_position(lua_State *state)
    {
        auto &world = room_world_taken(state);
        std::size_t index = room_object_index(state);

        world.place(index, array_of(read_vector(state, 2, "position")), world.state(index).rotation);
        return 0;
    }

    int room_object_set_rotation(lua_State *state)
    {
        auto &world = room_world_taken(state);
        std::size_t index = room_object_index(state);

        world.place(index, world.state(index).position, turn_of(read_vector(state, 2, "rotation")));
        return 0;
    }

    int room_object_set_velocity(lua_State *state)
    {
        room_world_taken(state).set_velocity(room_object_index(state), array_of(read_vector(state, 2, "velocity")));
        return 0;
    }

    int room_object_add_impulse(lua_State *state)
    {
        room_world_taken(state).add_impulse(room_object_index(state), array_of(read_vector(state, 2, "impulse")));
        return 0;
    }

    // A kinematic object goes there in that time, turned to the rotation when one is given
    int room_object_move_to(lua_State *state)
    {
        auto &world = room_world_of(state);
        std::size_t index = room_object_index(state);
        JPH::Vec3 position = read_vector(state, 2, "position");
        double seconds = luaL_checknumber(state, 3);

        if (!world.kinematic(index))
        {
            luaL_errorL(state, "moveTo moves a kinematic object, %s is dynamic", world.key(index).c_str());
        }

        if (!std::isfinite(seconds) || seconds < 0 || seconds > 3600)
        {
            luaL_errorL(state, "seconds must be 0 to 3600");
        }

        world.move_to(index, array_of(position), lua_isnoneornil(state, 4) ? world.state(index).rotation : turn_of(read_vector(state, 4, "rotation")), seconds);
        return 0;
    }

    int room_object_key(lua_State *state)
    {
        lua_pushstring(state, room_world_of(state).key(room_object_index(state)).c_str());
        return 1;
    }

    // The player that holds it now, nil while the server moves it
    int room_object_owner(lua_State *state)
    {
        auto *room = static_cast<ansekai::plugins::RoomLink *>(lua_tolightuserdata(state, lua_upvalueindex(1)));
        std::string holder = room->room_object_holder(room_world_of(state).key(room_object_index(state)));

        if (holder.empty())
        {
            lua_pushnil(state);
        }
        else
        {
            lua_pushstring(state, holder.c_str());
        }

        return 1;
    }

    // ansekai.room.world:object(key), nil when the world has no object of that key
    int room_world_object(lua_State *state)
    {
        auto &world = room_world_of(state);
        auto index = world.find(luaL_checkstring(state, 2));

        if (!index)
        {
            lua_pushnil(state);
            return 1;
        }

        constexpr std::array<std::pair<const char *, lua_CFunction>, 10> kMethods = {{{"position", room_object_position},
                                                                                     {"rotation", room_object_rotation},
                                                                                     {"velocity", room_object_velocity},
                                                                                     {"setPosition", room_object_set_position},
                                                                                     {"setRotation", room_object_set_rotation},
                                                                                     {"setVelocity", room_object_set_velocity},
                                                                                     {"addImpulse", room_object_add_impulse},
                                                                                     {"moveTo", room_object_move_to},
                                                                                     {"key", room_object_key},
                                                                                     {"owner", room_object_owner}}};

        lua_createtable(state, 0, static_cast<int>(kMethods.size()));

        for (const auto &[name, method] : kMethods)
        {
            lua_pushvalue(state, lua_upvalueindex(1));
            lua_pushinteger(state, static_cast<int>(*index));
            lua_pushcclosurek(state, method, name, 2, nullptr);
            lua_setfield(state, -2, name);
        }

        lua_setreadonly(state, -1, 1);
        return 1;
    }

    // Move a shape from one place to another and get the first thing it hits, a player that walks through a wall would hit it on the way
    // A shape that starts inside something hits it at fraction 0, depth says how far it is in
    int cast_shape(lua_State *state)
    {
        std::shared_ptr<World> world = shared_world(state, 1);
        Paying paying(*world->host);

        check_room(state, *world->host);

        JPH::Ref<JPH::Shape> shape = cast_shape_of(state, 2);
        JPH::Vec3 from = read_vector(state, 3, "from");
        JPH::Vec3 to = read_vector(state, 4, "to");
        JPH::Quat rotation = JPH::Quat::sEulerAngles(vector_option(state, 2, "rotation", JPH::Vec3::sZero()));
        JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(shape, JPH::Vec3::sOne(), JPH::RMat44::sRotationTranslation(rotation, JPH::RVec3(from)), to - from);
        JPH::ShapeCastSettings settings;

        // A wall of one side counts from both, and a shape that starts inside something says how deep
        settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
        settings.mReturnDeepestPoint = true;

        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;

        world->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector);

        if (!collector.HadHit())
        {
            lua_pushnil(state);
            return 1;
        }

        const JPH::ShapeCastResult &hit = collector.mHit;
        JPH::Vec3 axis = hit.mPenetrationAxis;
        JPH::Vec3 normal = axis.LengthSq() > 1.0e-12f ? -axis.Normalized() : JPH::Vec3::sZero();

        lua_createtable(state, 0, 5);
        push_body(state, world, hit.mBodyID2);
        lua_setfield(state, -2, "body");
        push_vector(state, JPH::Vec3(hit.mContactPointOn2));
        lua_setfield(state, -2, "point");
        push_vector(state, normal);
        lua_setfield(state, -2, "normal");
        lua_pushnumber(state, hit.mFraction);
        lua_setfield(state, -2, "fraction");
        lua_pushnumber(state, std::max(hit.mPenetrationDepth, 0.0f));
        lua_setfield(state, -2, "depth");

        return 1;
    }

    int list_contacts(lua_State *state)
    {
        std::shared_ptr<World> world = shared_world(state, 1);

        lua_createtable(state, static_cast<int>(world->last_contacts.size()), 0);

        int index = 1;

        for (const auto &[first, second] : world->last_contacts)
        {
            lua_createtable(state, 0, 2);
            push_body(state, world, first);
            lua_setfield(state, -2, "a");
            push_body(state, world, second);
            lua_setfield(state, -2, "b");
            lua_rawseti(state, -2, index++);
        }

        return 1;
    }

    int find_body(lua_State *state)
    {
        std::shared_ptr<World> world = shared_world(state, 1);
        double number = luaL_checknumber(state, 2);

        // A number out of range, NaN among them, is no body and can't be turned into an id
        if (!(number >= 0 && number <= 4294967295.0))
        {
            lua_pushnil(state);
            return 1;
        }

        JPH::BodyID id(static_cast<JPH::uint32>(number));

        if (!world->system.GetBodyInterface().IsAdded(id))
        {
            lua_pushnil(state);
            return 1;
        }

        push_body(state, world, id);

        return 1;
    }

    int count_bodies(lua_State *state)
    {
        lua_pushinteger(state, static_cast<int>(world_at(state, 1).system.GetNumBodies()));

        return 1;
    }

    int body_id(lua_State *state)
    {
        lua_pushnumber(state, body_at(state, 1).id.GetIndexAndSequenceNumber());

        return 1;
    }

    int body_valid(lua_State *state)
    {
        BodyHandle &body = body_at(state, 1);

        lua_pushboolean(state, body.world->system.GetBodyInterface().IsAdded(body.id) ? 1 : 0);

        return 1;
    }

    int body_position(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        push_vector(state, JPH::Vec3(body.world->system.GetBodyInterface().GetPosition(body.id)));

        return 1;
    }

    int body_rotation(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        push_vector(state, body.world->system.GetBodyInterface().GetRotation(body.id).GetEulerAngles());

        return 1;
    }

    int body_velocity(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        push_vector(state, body.world->system.GetBodyInterface().GetLinearVelocity(body.id));

        return 1;
    }

    int body_spin(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        push_vector(state, body.world->system.GetBodyInterface().GetAngularVelocity(body.id));

        return 1;
    }

    int body_active(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        lua_pushboolean(state, body.world->system.GetBodyInterface().IsActive(body.id) ? 1 : 0);

        return 1;
    }

    int body_set_position(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);
        Paying paying(*body.world->host);

        body.world->system.GetBodyInterface().SetPosition(body.id, JPH::RVec3(read_vector(state, 2, "position")), JPH::EActivation::Activate);

        return 0;
    }

    int body_set_rotation(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);
        Paying paying(*body.world->host);

        body.world->system.GetBodyInterface().SetRotation(body.id, JPH::Quat::sEulerAngles(read_vector(state, 2, "rotation")), JPH::EActivation::Activate);

        return 0;
    }

    int body_set_velocity(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        body.world->system.GetBodyInterface().SetLinearVelocity(body.id, read_vector(state, 2, "velocity"));

        return 0;
    }

    int body_set_spin(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        body.world->system.GetBodyInterface().SetAngularVelocity(body.id, read_vector(state, 2, "spin"));

        return 0;
    }

    int body_add_force(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        body.world->system.GetBodyInterface().AddForce(body.id, read_vector(state, 2, "force"));

        return 0;
    }

    int body_add_impulse(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        body.world->system.GetBodyInterface().AddImpulse(body.id, read_vector(state, 2, "impulse"));

        return 0;
    }

    // A kinematic body gets there in the next step and pushes what is in the way
    int body_move_to(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);
        JPH::BodyInterface &bodies = body.world->system.GetBodyInterface();
        double seconds = luaL_checknumber(state, 3);

        if (bodies.GetMotionType(body.id) != JPH::EMotionType::Kinematic)
        {
            luaL_errorL(state, "only a kinematic body moves to a place");
        }

        // A tiny time turns into a float of zero, the velocity of the body would be infinite
        if (!std::isfinite(seconds) || seconds < 1.0 / 240 || seconds > 3600)
        {
            luaL_errorL(state, "seconds must be between 1/240 and 3600");
        }

        bodies.MoveKinematic(body.id, JPH::RVec3(read_vector(state, 2, "position")), bodies.GetRotation(body.id), static_cast<float>(seconds));

        return 0;
    }

    int body_remove(lua_State *state)
    {
        BodyHandle &body = body_at(state, 1);
        Paying paying(*body.world->host);
        JPH::BodyInterface &bodies = body.world->system.GetBodyInterface();

        if (bodies.IsAdded(body.id))
        {
            bodies.RemoveBody(body.id);
            bodies.DestroyBody(body.id);
        }

        return 0;
    }

    int body_equal(lua_State *state)
    {
        auto *first = static_cast<BodyHandle *>(lua_touserdatatagged(state, 1, kBodyTag));
        auto *second = static_cast<BodyHandle *>(lua_touserdatatagged(state, 2, kBodyTag));

        lua_pushboolean(state, first != nullptr && second != nullptr && first->world == second->world && first->id == second->id ? 1 : 0);

        return 1;
    }

    int body_text(lua_State *state)
    {
        lua_pushfstringL(state, "body %u", body_at(state, 1).id.GetIndexAndSequenceNumber());

        return 1;
    }

    // A metatable that the code can use but never change
    void make_type(lua_State *state, int tag, const char *name, std::initializer_list<std::pair<const char *, lua_CFunction>> methods)
    {
        lua_createtable(state, 0, 4);
        lua_createtable(state, 0, static_cast<int>(methods.size()));

        for (const auto &[method, function] : methods)
        {
            lua_pushcfunction(state, function, method);
            lua_setfield(state, -2, method);
        }

        lua_setreadonly(state, -1, 1);
        lua_setfield(state, -2, "__index");

        lua_pushstring(state, name);
        lua_setfield(state, -2, "__type");

        lua_pushstring(state, "locked");
        lua_setfield(state, -2, "__metatable");

        if (tag == kBodyTag)
        {
            lua_pushcfunction(state, body_equal, "__eq");
            lua_setfield(state, -2, "__eq");
            lua_pushcfunction(state, body_text, "__tostring");
            lua_setfield(state, -2, "__tostring");
        }

        lua_setreadonly(state, -1, 1);
        lua_setuserdatametatable(state, tag);
    }
} // namespace

/**
 * Push the ansekai.physics table
 */
void ansekai::plugins::physics::open(lua_State *state, Host &host)
{
    start_jolt();

    // Luau calls these when it collects a handle or closes the machine
    lua_setuserdatadtor(state, kWorldTag, [](lua_State *, void *data) { static_cast<WorldHandle *>(data)->~WorldHandle(); });
    lua_setuserdatadtor(state, kBodyTag, [](lua_State *, void *data) { static_cast<BodyHandle *>(data)->~BodyHandle(); });

    make_type(state, kWorldTag, "World",
              {{"addBox", add_box},
               {"addSphere", add_sphere},
               {"addCapsule", add_capsule},
               {"step", step_world},
               {"raycast", cast_ray},
               {"castShape", cast_shape},
               {"contacts", list_contacts},
               {"body", find_body},
               {"bodyCount", count_bodies}});

    make_type(state, kBodyTag, "Body",
              {{"id", body_id},
               {"valid", body_valid},
               {"position", body_position},
               {"rotation", body_rotation},
               {"velocity", body_velocity},
               {"spin", body_spin},
               {"active", body_active},
               {"setPosition", body_set_position},
               {"setRotation", body_set_rotation},
               {"setVelocity", body_set_velocity},
               {"setSpin", body_set_spin},
               {"addForce", body_add_force},
               {"addImpulse", body_add_impulse},
               {"moveTo", body_move_to},
               {"remove", body_remove}});

    lua_createtable(state, 0, 1);
    lua_pushlightuserdata(state, &host);
    lua_pushcclosure(state, make_world, "world", 1);
    lua_setfield(state, -2, "world");
    lua_setreadonly(state, -1, 1);
}

namespace
{
    ansekai::plugins::RoomLink &sync_room_of(lua_State *state)
    {
        return *static_cast<ansekai::plugins::RoomLink *>(lua_tolightuserdata(state, lua_upvalueindex(1)));
    }

    JPH::Vec3 vector_of(const nlohmann::json &value)
    {
        return JPH::Vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
    }

    // A synced object as a table: its turn in radians around x, y and z like an object of the world, no owner for one the server moves
    void push_synced(lua_State *state, const nlohmann::json &object)
    {
        const auto &rotation = object["rotation"];

        lua_createtable(state, 0, 7);
        lua_pushnumber(state, object["object"].get<double>());
        lua_setfield(state, -2, "id");

        if (!object["owner"].get<std::string>().empty())
        {
            lua_pushstring(state, object["owner"].get<std::string>().c_str());
            lua_setfield(state, -2, "owner");
        }

        lua_pushstring(state, object["prefab"].get<std::string>().c_str());
        lua_setfield(state, -2, "prefab");

        if (object.contains("key"))
        {
            lua_pushstring(state, object["key"].get<std::string>().c_str());
            lua_setfield(state, -2, "key");
        }

        push_vector(state, vector_of(object["position"]));
        lua_setfield(state, -2, "position");
        push_vector(state, angles_of({rotation[0].get<float>(), rotation[1].get<float>(), rotation[2].get<float>(), rotation[3].get<float>()}));
        lua_setfield(state, -2, "rotation");
        push_vector(state, vector_of(object["velocity"]));
        lua_setfield(state, -2, "velocity");
    }

    int room_sync_objects(lua_State *state)
    {
        std::optional<std::string> owner;

        if (!lua_isnoneornil(state, 1))
        {
            owner = luaL_checkstring(state, 1);
        }

        nlohmann::json objects = sync_room_of(state).room_synced(owner);

        lua_createtable(state, static_cast<int>(objects.size()), 0);

        for (std::size_t index = 0; index < objects.size(); index++)
        {
            push_synced(state, objects[index]);
            lua_rawseti(state, -2, static_cast<int>(index + 1));
        }

        return 1;
    }

    // Where the first object of a player is, its character in most games
    int room_sync_position(lua_State *state)
    {
        nlohmann::json objects = sync_room_of(state).room_synced(std::string(luaL_checkstring(state, 1)));

        if (objects.empty())
        {
            lua_pushnil(state);
        }
        else
        {
            push_vector(state, vector_of(objects[0]["position"]));
        }

        return 1;
    }
}

/**
 * Push the table of ansekai.room.sync
 */
void ansekai::plugins::physics::open_room_sync(lua_State *state, RoomLink &room)
{
    lua_createtable(state, 0, 2);
    lua_pushlightuserdata(state, &room);
    lua_pushcclosurek(state, room_sync_objects, "objects", 1, nullptr);
    lua_setfield(state, -2, "objects");
    lua_pushlightuserdata(state, &room);
    lua_pushcclosurek(state, room_sync_position, "position", 1, nullptr);
    lua_setfield(state, -2, "position");
    lua_setreadonly(state, -1, 1);
}

/**
 * Set up Jolt once for the process
 */
void ansekai::plugins::physics::start()
{
    start_jolt();
}

/**
 * Push the table of the world of a room
 */
void ansekai::plugins::physics::open_room_world(lua_State *state, RoomLink &room)
{
    lua_createtable(state, 0, 3);
    lua_pushlightuserdata(state, &room);
    lua_pushcclosurek(state, room_world_raycast, "raycast", 1, nullptr);
    lua_setfield(state, -2, "raycast");
    lua_pushlightuserdata(state, &room);
    lua_pushcclosurek(state, room_world_cast, "castShape", 1, nullptr);
    lua_setfield(state, -2, "castShape");
    lua_pushlightuserdata(state, &room);
    lua_pushcclosurek(state, room_world_object, "object", 1, nullptr);
    lua_setfield(state, -2, "object");
    lua_setreadonly(state, -1, 1);
}
