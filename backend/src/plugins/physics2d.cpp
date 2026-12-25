#include "ansekai/plugins/physics.hpp"
#include "ansekai/plugins/step_time.hpp"

#include <box2d/box2d.h>

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <unordered_map>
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
constexpr int kWorldTag = 43; // Next to the tags of the 3D handles
constexpr int kBodyTag = 44;
constexpr float kMaxSize = 10000.0f; // Meters, like in 3D
constexpr int kSubSteps = 4; // What Box2D asks for, more is steadier and slower
constexpr std::size_t kMaxContacts = 1024;
constexpr int kMinPairs = 64; // Like in 3D, the pairs of shapes that touch in a world are twice its bodies at most
constexpr int64_t kPairBytes = 1200; // What a pair takes in the memory of the machine, with the arrays that hold them twice while they grow
constexpr int kWallsOfBody = 8; // And as many more for each body with walls, floors and platforms: one that lies on tiles touches a few of them
constexpr int kSensorOverlaps = 65536; // Box2D finds the overlaps of sensors outside the limit of pairs, sensors times bodies stays below this
constexpr int kMinSensors = 4;
constexpr double kPi = 3.14159265358979323846;

namespace
{
    // Box2D keeps its worlds in one array of the process, making and dropping one must not race
    std::mutex worlds_mutex;
    std::unordered_map<std::string, int> worlds_of_game; // Under the mutex, so one game can't take every slot of the process

    struct World
    {
        Host *host;
        std::string game;
        b2WorldId id;
        int bodies = 0;
        int max_bodies;
        int max_pairs;
        int sensors = 0;
        int max_sensors;
        int pairs_left = 0; // New pairs this step may still make, below zero only with walls and platforms
        int64_t pairs_that_fit = 0; // In the memory the machine has left
        ansekai::plugins::physics::StepTime time;
        std::vector<std::pair<b2BodyId, b2BodyId>> last_contacts;

        World(Host &owner, b2WorldId world, int limit)
            : host(&owner), game(owner.game), id(world), max_bodies(limit), max_pairs(std::max(limit * 2, kMinPairs)),
              max_sensors(std::max(kSensorOverlaps / limit, kMinSensors))
        {
        }

        ~World()
        {
            {
                std::scoped_lock lock(worlds_mutex);

                b2DestroyWorld(id);

                if (auto found = worlds_of_game.find(game); found != worlds_of_game.end() && --found->second <= 0)
                {
                    worlds_of_game.erase(found);
                }
            }

            host->worlds--;
        }

        World(const World &) = delete;
        World &operator=(const World &) = delete;
    };

    struct WorldHandle
    {
        std::shared_ptr<World> world;
    };

    struct BodyHandle
    {
        std::shared_ptr<World> world;
        b2BodyId id;
    };

    void *allocate_block(unsigned int size, int alignment)
    {
        return ansekai::plugins::physics::allocate(size, static_cast<std::size_t>(alignment));
    }

    void start_box2d()
    {
        static std::once_flag once;

        std::call_once(once, [] { b2SetAllocator(allocate_block, ansekai::plugins::physics::release); });
    }

    bool moved_by_physics(b2ShapeId shape)
    {
        return b2Body_GetType(b2Shape_GetBody(shape)) == b2_dynamicBody;
    }

    // Box2D makes a contact for every two shapes whose boxes overlap, thousands of bodies on one spot are millions of them in one step
    // that can't be stopped, so past the pairs of the world new ones don't touch until others part, like Jolt does with its limit.
    // Walls and platforms, what the physics doesn't move itself, have pairs of their own (kWallsOfBody): a floor stays a floor beside a pile that used up the
    // others. Box2D asks before it looks for more pairs whether that makes sense at all, without shapes or with the first one alone for those with a wall
    // (cmake/box2d-pairs.cmake), and with the second one alone whether a body that moves far may go on looking for what it hits (cmake/box2d-hits.cmake),
    // that makes no pair. Past the time of the step all of them end, a body then moves on like one that isn't fast
    bool allow_pair(b2ShapeId first, b2ShapeId second, void *context)
    {
        World *world = static_cast<World *>(context);

        if (world->time.ask())
        {
            return false;
        }

        bool is_pair = B2_IS_NON_NULL(first) && B2_IS_NON_NULL(second);

        if (!is_pair && B2_IS_NON_NULL(second))
        {
            return true;
        }

        bool with_wall = is_pair ? !moved_by_physics(first) || !moved_by_physics(second) : B2_IS_NON_NULL(first);

        if (world->pairs_left <= (with_wall ? -world->max_bodies * kWallsOfBody : 0) || world->pairs_that_fit <= 0)
        {
            return false;
        }

        world->pairs_left -= is_pair ? 1 : 0;
        world->pairs_that_fit -= is_pair ? 1 : 0;

        return true;
    }

    Host &host_of(lua_State *state)
    {
        return *static_cast<Host *>(lua_tolightuserdata(state, lua_upvalueindex(1)));
    }

    // The bytes the machine may still take, for Luau and physics together
    int64_t room_left(const Host &host)
    {
        return static_cast<int64_t>(*host.max_memory) - static_cast<int64_t>(*host.lua_memory) - std::max<int64_t>(host.bytes, 0);
    }

    void check_room(lua_State *state, Host &host)
    {
        if (room_left(host) <= 0)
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

    // A vector of Luau, its z is left out, or a table with x and y or with two numbers
    b2Vec2 read_vector(lua_State *state, int index, const char *what)
    {
        index = lua_absindex(state, index);

        if (const float *vector = lua_tovector(state, index))
        {
            return {finite(state, vector[0], what), finite(state, vector[1], what)};
        }

        if (!lua_istable(state, index))
        {
            luaL_errorL(state, "%s must be a vector", what);
        }

        double values[2] = {0, 0};
        const char *names[2] = {"x", "y"};

        for (int axis = 0; axis < 2; axis++)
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

        return {finite(state, values[0], what), finite(state, values[1], what)};
    }

    void push_vector(lua_State *state, b2Vec2 vector)
    {
        lua_pushvector(state, vector.x, vector.y, 0);
    }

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

    b2Vec2 vector_option(lua_State *state, int options, const char *name, b2Vec2 fallback)
    {
        if (!has_option(state, options, name))
        {
            return fallback;
        }

        b2Vec2 value = read_vector(state, -1, name);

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

    b2BodyType motion_option(lua_State *state, int options)
    {
        if (!has_option(state, options, "motion"))
        {
            return b2_dynamicBody;
        }

        const char *motion = lua_tostring(state, -1);
        std::string_view name = motion != nullptr ? motion : "";

        lua_pop(state, 1);

        if (name == "dynamic")
        {
            return b2_dynamicBody;
        }

        if (name == "static")
        {
            return b2_staticBody;
        }

        if (name == "kinematic")
        {
            return b2_kinematicBody;
        }

        luaL_errorL(state, "motion is \"dynamic\", \"static\" or \"kinematic\"");
    }

    float size_of(lua_State *state, double value, const char *what)
    {
        if (!std::isfinite(value) || value <= 0.001 || value > kMaxSize)
        {
            luaL_errorL(state, "%s must be between 0.001 and %g", what, static_cast<double>(kMaxSize));
        }

        return static_cast<float>(value);
    }

    std::shared_ptr<World> shared_world(lua_State *state, int index)
    {
        auto *handle = static_cast<WorldHandle *>(lua_touserdatatagged(state, index, kWorldTag));

        if (handle == nullptr)
        {
            luaL_typeerrorL(state, index, "world2d");
        }

        return handle->world;
    }

    BodyHandle &body_at(lua_State *state, int index)
    {
        auto *handle = static_cast<BodyHandle *>(lua_touserdatatagged(state, index, kBodyTag));

        if (handle == nullptr)
        {
            luaL_typeerrorL(state, index, "body2d");
        }

        return *handle;
    }

    // Box2D stops the server on an old id, every call checks first
    BodyHandle &live_body(lua_State *state, int index)
    {
        BodyHandle &body = body_at(state, index);

        if (!b2Body_IsValid(body.id))
        {
            luaL_errorL(state, "this body was removed");
        }

        return body;
    }

    void push_body(lua_State *state, const std::shared_ptr<World> &world, b2BodyId id)
    {
        void *memory = lua_newuserdatataggedwithmetatable(state, sizeof(BodyHandle), kBodyTag);

        new (memory) BodyHandle{world, id};
    }

    // A number for the code, the world part is the same for every body of a world
    double number_of(b2BodyId id)
    {
        return static_cast<double>(id.index1) * 65536.0 + id.generation;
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
        b2WorldDef definition = b2DefaultWorldDef();

        definition.gravity = vector_option(state, 1, "gravity", {0, -9.81f});

        // The handle comes first: running out of the memory of the code here, after Box2D gave a slot, would leave the slot with no one to give it back
        void *memory = lua_newuserdatataggedwithmetatable(state, sizeof(WorldHandle), kWorldTag);
        auto *handle = new (memory) WorldHandle{nullptr};
        b2WorldId id = b2_nullWorldId;
        bool share_used = false;

        {
            std::scoped_lock lock(worlds_mutex);
            int &held = worlds_of_game[host.game];

            if (held >= ansekai::plugins::physics::kGameWorlds2D)
            {
                share_used = true;
            }
            else
            {
                id = b2CreateWorld(&definition);
                held += b2World_IsValid(id) ? 1 : 0;
            }

            if (held == 0)
            {
                worlds_of_game.erase(host.game);
            }
        }

        if (share_used)
        {
            luaL_errorL(state, "a game has at most %d 2D worlds on a server, drop the ones it no longer uses", ansekai::plugins::physics::kGameWorlds2D);
        }

        // Every slot of the server can be taken
        if (!b2World_IsValid(id))
        {
            luaL_errorL(state, "this server has no room for another 2D world now");
        }

        host.worlds++;
        handle->world = std::make_shared<World>(host, id, bodies);

        b2World_SetCustomFilterCallback(id, allow_pair, handle->world.get());

        return 1;
    }

    // Every shape takes the same options for where it is and how it moves
    template <typename MakeShape>
    int add_body(lua_State *state, float area, MakeShape make_shape)
    {
        std::shared_ptr<World> world = shared_world(state, 1);
        Paying paying(*world->host);

        check_room(state, *world->host);

        if (world->bodies >= world->max_bodies)
        {
            luaL_errorL(state, "this world is full, ask for more with maxBodies");
        }

        b2BodyDef definition = b2DefaultBodyDef();

        definition.type = motion_option(state, 2);
        definition.position = vector_option(state, 2, "position", {0, 0});
        definition.rotation = b2MakeRot(static_cast<float>(number_option(state, 2, "angle", 0, -1000 * kPi, 1000 * kPi)));
        definition.linearVelocity = vector_option(state, 2, "velocity", {0, 0});
        definition.fixedRotation = flag_option(state, 2, "fixedRotation");
        definition.isBullet = flag_option(state, 2, "bullet");

        b2ShapeDef shape = b2DefaultShapeDef();

        shape.material.friction = static_cast<float>(number_option(state, 2, "friction", 0.6, 0, 10));
        shape.material.restitution = static_cast<float>(number_option(state, 2, "restitution", 0, 0, 1));
        shape.isSensor = flag_option(state, 2, "sensor");
        shape.enableSensorEvents = true;  // A sensor only hears shapes that say so

        if (shape.isSensor && world->sensors >= world->max_sensors)
        {
            luaL_errorL(state, "a world of %d bodies has at most %d sensors, a smaller maxBodies takes more", world->max_bodies, world->max_sensors);
        }

        shape.enableContactEvents = true; // Off by default in Box2D, contacts() needs them
        shape.density = static_cast<float>(number_option(state, 2, "mass", area, 0.001, 1e6)) / area;

        b2BodyId id = b2CreateBody(world->id, &definition);

        make_shape(id, shape);
        world->bodies++;
        world->sensors += shape.isSensor ? 1 : 0;
        push_body(state, world, id);

        return 1;
    }

    int add_box(lua_State *state)
    {
        luaL_checktype(state, 2, LUA_TTABLE);

        b2Vec2 size = vector_option(state, 2, "size", {1, 1});
        float width = size_of(state, size.x, "size");
        float height = size_of(state, size.y, "size");

        return add_body(state, width * height, [width, height](b2BodyId body, const b2ShapeDef &shape)
        {
            b2Polygon box = b2MakeBox(width / 2, height / 2);

            b2CreatePolygonShape(body, &shape, &box);
        });
    }

    int add_circle(lua_State *state)
    {
        luaL_checktype(state, 2, LUA_TTABLE);

        float radius = size_of(state, number_option(state, 2, "radius", 0.5, 0, kMaxSize), "radius");

        return add_body(state, static_cast<float>(kPi) * radius * radius, [radius](b2BodyId body, const b2ShapeDef &shape)
        {
            b2Circle circle = {{0, 0}, radius};

            b2CreateCircleShape(body, &shape, &circle);
        });
    }

    int add_capsule(lua_State *state)
    {
        luaL_checktype(state, 2, LUA_TTABLE);

        float radius = size_of(state, number_option(state, 2, "radius", 0.5, 0, kMaxSize), "radius");
        float length = size_of(state, number_option(state, 2, "length", 1, 0, kMaxSize), "length");

        // Standing up, the length is its straight part
        return add_body(state, 2 * radius * length + static_cast<float>(kPi) * radius * radius, [radius, length](b2BodyId body, const b2ShapeDef &shape)
        {
            b2Capsule capsule = {{0, -length / 2}, {0, length / 2}, radius};

            b2CreateCapsuleShape(body, &shape, &capsule);
        });
    }

    int step_world(lua_State *state)
    {
        std::shared_ptr<World> world = shared_world(state, 1);
        Paying paying(*world->host);
        double seconds = luaL_checknumber(state, 2);

        if (!std::isfinite(seconds) || seconds <= 0)
        {
            luaL_errorL(state, "seconds must be more than zero");
        }

        world->pairs_left = world->max_pairs - b2World_GetCounters(world->id).contactCount;
        world->pairs_that_fit = room_left(*world->host) / kPairBytes;
        world->time.start(world->host->deadline());
        b2World_Step(world->id, static_cast<float>(std::min(seconds, ansekai::plugins::physics::kMaxStepSeconds)), kSubSteps);

        // The events only last until the next step and a removed body would take its shapes along, so they are read now
        world->last_contacts.clear();

        b2ContactEvents contacts = b2World_GetContactEvents(world->id);

        for (int index = 0; index < contacts.beginCount && world->last_contacts.size() < kMaxContacts; index++)
        {
            world->last_contacts.emplace_back(b2Shape_GetBody(contacts.beginEvents[index].shapeIdA), b2Shape_GetBody(contacts.beginEvents[index].shapeIdB));
        }

        b2SensorEvents sensors = b2World_GetSensorEvents(world->id);

        for (int index = 0; index < sensors.beginCount && world->last_contacts.size() < kMaxContacts; index++)
        {
            world->last_contacts.emplace_back(b2Shape_GetBody(sensors.beginEvents[index].sensorShapeId), b2Shape_GetBody(sensors.beginEvents[index].visitorShapeId));
        }

        return 0;
    }

    int cast_ray(lua_State *state)
    {
        std::shared_ptr<World> world = shared_world(state, 1);
        b2Vec2 from = read_vector(state, 2, "from");
        b2Vec2 to = read_vector(state, 3, "to");
        b2RayResult hit = b2World_CastRayClosest(world->id, from, b2Sub(to, from), b2DefaultQueryFilter());

        if (!hit.hit)
        {
            lua_pushnil(state);
            return 1;
        }

        lua_createtable(state, 0, 4);
        push_body(state, world, b2Shape_GetBody(hit.shapeId));
        lua_setfield(state, -2, "body");
        push_vector(state, hit.point);
        lua_setfield(state, -2, "point");
        push_vector(state, hit.normal);
        lua_setfield(state, -2, "normal");
        lua_pushnumber(state, hit.fraction);
        lua_setfield(state, -2, "fraction");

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

        if (!std::isfinite(number) || number < 0 || number > 140737488355327.0)
        {
            lua_pushnil(state);
            return 1;
        }

        auto whole = static_cast<int64_t>(number);
        b2BodyId id = {static_cast<int32_t>(whole / 65536), world->id.index1 > 0 ? static_cast<uint16_t>(world->id.index1 - 1) : uint16_t{0}, static_cast<uint16_t>(whole % 65536)};

        // A body of another world has another world part, so it isn't found here
        if (id.index1 == 0 || !b2Body_IsValid(id) || b2Body_GetWorld(id).index1 != world->id.index1)
        {
            lua_pushnil(state);
            return 1;
        }

        push_body(state, world, id);

        return 1;
    }

    int count_bodies(lua_State *state)
    {
        lua_pushinteger(state, shared_world(state, 1)->bodies);

        return 1;
    }

    int body_id(lua_State *state)
    {
        lua_pushnumber(state, number_of(body_at(state, 1).id));

        return 1;
    }

    int body_valid(lua_State *state)
    {
        lua_pushboolean(state, b2Body_IsValid(body_at(state, 1).id) ? 1 : 0);

        return 1;
    }

    int body_position(lua_State *state)
    {
        push_vector(state, b2Body_GetPosition(live_body(state, 1).id));

        return 1;
    }

    int body_angle(lua_State *state)
    {
        lua_pushnumber(state, b2Rot_GetAngle(b2Body_GetRotation(live_body(state, 1).id)));

        return 1;
    }

    int body_velocity(lua_State *state)
    {
        push_vector(state, b2Body_GetLinearVelocity(live_body(state, 1).id));

        return 1;
    }

    int body_spin(lua_State *state)
    {
        lua_pushnumber(state, b2Body_GetAngularVelocity(live_body(state, 1).id));

        return 1;
    }

    int body_active(lua_State *state)
    {
        lua_pushboolean(state, b2Body_IsAwake(live_body(state, 1).id) ? 1 : 0);

        return 1;
    }

    int body_set_position(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);
        Paying paying(*body.world->host);

        b2Body_SetTransform(body.id, read_vector(state, 2, "position"), b2Body_GetRotation(body.id));
        b2Body_SetAwake(body.id, true);

        return 0;
    }

    int body_set_angle(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);
        Paying paying(*body.world->host);

        b2Body_SetTransform(body.id, b2Body_GetPosition(body.id), b2MakeRot(finite(state, luaL_checknumber(state, 2), "angle")));
        b2Body_SetAwake(body.id, true);

        return 0;
    }

    int body_set_velocity(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        b2Body_SetLinearVelocity(body.id, read_vector(state, 2, "velocity"));

        return 0;
    }

    int body_set_spin(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        b2Body_SetAngularVelocity(body.id, finite(state, luaL_checknumber(state, 2), "spin"));

        return 0;
    }

    int body_add_force(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        b2Body_ApplyForceToCenter(body.id, read_vector(state, 2, "force"), true);

        return 0;
    }

    int body_add_impulse(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);

        b2Body_ApplyLinearImpulseToCenter(body.id, read_vector(state, 2, "impulse"), true);

        return 0;
    }

    // A kinematic body gets there in the next step and pushes what is in the way
    int body_move_to(lua_State *state)
    {
        BodyHandle &body = live_body(state, 1);
        double seconds = luaL_checknumber(state, 3);

        if (b2Body_GetType(body.id) != b2_kinematicBody)
        {
            luaL_errorL(state, "only a kinematic body moves to a place");
        }

        // A tiny time turns into a float of zero, the velocity of the body would be infinite
        if (!std::isfinite(seconds) || seconds < 1.0 / 240 || seconds > 3600)
        {
            luaL_errorL(state, "seconds must be between 1/240 and 3600");
        }

        b2Body_SetTargetTransform(body.id, {read_vector(state, 2, "position"), b2Body_GetRotation(body.id)}, static_cast<float>(seconds));

        return 0;
    }

    int body_remove(lua_State *state)
    {
        BodyHandle &body = body_at(state, 1);

        if (b2Body_IsValid(body.id))
        {
            b2ShapeId shape = b2_nullShapeId;

            // Each body has one shape, a sensor gives its place back
            if (b2Body_GetShapes(body.id, &shape, 1) == 1 && b2Shape_IsSensor(shape))
            {
                body.world->sensors--;
            }

            b2DestroyBody(body.id);
            body.world->bodies--;
        }

        return 0;
    }

    int body_equal(lua_State *state)
    {
        auto *first = static_cast<BodyHandle *>(lua_touserdatatagged(state, 1, kBodyTag));
        auto *second = static_cast<BodyHandle *>(lua_touserdatatagged(state, 2, kBodyTag));

        lua_pushboolean(state, first != nullptr && second != nullptr && first->world == second->world && B2_ID_EQUALS(first->id, second->id) ? 1 : 0);

        return 1;
    }

    int body_text(lua_State *state)
    {
        lua_pushfstringL(state, "body2d %.0f", number_of(body_at(state, 1).id));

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
 * Push the ansekai.physics2d table
 */
void ansekai::plugins::physics::open_2d(lua_State *state, Host &host)
{
    start_box2d();

    lua_setuserdatadtor(state, kWorldTag, [](lua_State *, void *data) { static_cast<WorldHandle *>(data)->~WorldHandle(); });
    lua_setuserdatadtor(state, kBodyTag, [](lua_State *, void *data) { static_cast<BodyHandle *>(data)->~BodyHandle(); });

    make_type(state, kWorldTag, "World2D",
              {{"addBox", add_box},
               {"addCircle", add_circle},
               {"addCapsule", add_capsule},
               {"step", step_world},
               {"raycast", cast_ray},
               {"contacts", list_contacts},
               {"body", find_body},
               {"bodyCount", count_bodies}});

    make_type(state, kBodyTag, "Body2D",
              {{"id", body_id},
               {"valid", body_valid},
               {"position", body_position},
               {"angle", body_angle},
               {"velocity", body_velocity},
               {"spin", body_spin},
               {"active", body_active},
               {"setPosition", body_set_position},
               {"setAngle", body_set_angle},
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
