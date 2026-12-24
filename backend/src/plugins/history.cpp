#include "ansekai/plugins/history.hpp"

#include "ansekai/plugins/vm.hpp"

#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <limits>

/**
 * Usings
 */
using ansekai::plugins::RoomLink;
using ansekai::plugins::history::Hit;
using ansekai::plugins::history::History;
using ansekai::plugins::history::Kind;
using ansekai::plugins::history::Pose;
using ansekai::plugins::history::Shape;
using ansekai::plugins::history::Touch;
using ansekai::plugins::history::Vector;

/**
 * Constants
 */
constexpr float kMaxCoordinate = 1e6f;
constexpr float kMaxRadius = 1e4f;
constexpr float kFlatDepth = kMaxCoordinate; // Half of the depth of a rect, as deep as the world so z never misses it
constexpr float kMaxDistance = 1e6f;
constexpr float kTiny = 1e-8f;
constexpr std::size_t kMaxIdSize = 128;

namespace
{
    Vector add(Vector a, Vector b)
    {
        return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
    }

    Vector sub(Vector a, Vector b)
    {
        return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    }

    Vector scale(Vector a, float value)
    {
        return {a[0] * value, a[1] * value, a[2] * value};
    }

    float dot(Vector a, Vector b)
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    Vector normalized(Vector a)
    {
        float length = std::sqrt(dot(a, a));

        return length > kTiny ? scale(a, 1.0f / length) : Vector{0, 1, 0};
    }

    Vector lerp(Vector a, Vector b, float amount)
    {
        return add(a, scale(sub(b, a), amount));
    }

    // The point of a segment nearest to a point
    Vector nearest_on_segment(Vector point, Vector a, Vector b)
    {
        Vector along = sub(b, a);
        float length = dot(along, along);
        float amount = length > kTiny ? std::clamp(dot(sub(point, a), along) / length, 0.0f, 1.0f) : 0.0f;

        return add(a, scale(along, amount));
    }

    // A ray against a sphere, the distance along the ray or nothing, a ray that starts inside touches at once
    std::optional<float> ray_sphere(Vector origin, Vector direction, Vector center, float radius)
    {
        Vector from = sub(origin, center);
        float b = dot(from, direction);
        float c = dot(from, from) - radius * radius;

        if (c <= 0)
        {
            return 0.0f;
        }

        float h = b * b - c;

        if (h < 0 || b > 0)
        {
            return std::nullopt;
        }

        return -b - std::sqrt(h);
    }

    // A ray against a capsule, its side first and then its round ends
    std::optional<float> ray_capsule(Vector origin, Vector direction, Vector a, Vector b, float radius)
    {
        Vector inside = sub(origin, nearest_on_segment(origin, a, b));

        if (dot(inside, inside) <= radius * radius)
        {
            return 0.0f;
        }

        Vector along = sub(b, a);
        Vector from = sub(origin, a);
        float baba = dot(along, along);
        float bard = dot(along, direction);
        float baoa = dot(along, from);
        float rdoa = dot(direction, from);
        float oaoa = dot(from, from);
        float qa = baba - bard * bard;
        std::optional<float> best;

        if (qa > kTiny)
        {
            float qb = baba * rdoa - baoa * bard;
            float qc = baba * oaoa - baoa * baoa - radius * radius * baba;
            float h = qb * qb - qa * qc;

            if (h >= 0)
            {
                float t = (-qb - std::sqrt(h)) / qa;
                float y = baoa + t * bard;

                if (t >= 0 && y > 0 && y < baba)
                {
                    return t;
                }
            }
        }

        for (Vector end : {a, b})
        {
            if (auto t = ray_sphere(origin, direction, end, radius); t && (!best || *t < *best))
            {
                best = t;
            }
        }

        return best;
    }

    // A ray against a box that stands straight, the slabs of its three axes
    std::optional<float> ray_box(Vector origin, Vector direction, Vector center, Vector half)
    {
        float near = 0;
        float far = std::numeric_limits<float>::max();

        for (int axis = 0; axis < 3; axis++)
        {
            float low = center[axis] - half[axis];
            float high = center[axis] + half[axis];

            if (std::abs(direction[axis]) < kTiny)
            {
                if (origin[axis] < low || origin[axis] > high)
                {
                    return std::nullopt;
                }

                continue;
            }

            float first = (low - origin[axis]) / direction[axis];
            float second = (high - origin[axis]) / direction[axis];

            near = std::max(near, std::min(first, second));
            far = std::min(far, std::max(first, second));

            if (near > far)
            {
                return std::nullopt;
            }
        }

        return near;
    }

    Vector normal_of(const Shape &shape, Vector point, Vector direction)
    {
        switch (shape.kind)
        {
            case Kind::Sphere:
                return normalized(sub(point, shape.a));
            case Kind::Capsule:
                return normalized(sub(point, nearest_on_segment(point, shape.a, shape.b)));
            case Kind::Box:
            {
                // The face the point sits on, the axis where it is deepest out of the center
                Vector local = sub(point, shape.a);
                int axis = 0;
                float most = -1;

                for (int index = 0; index < 3; index++)
                {
                    float depth = shape.b[index] > kTiny ? std::abs(local[index]) / shape.b[index] : 0;

                    if (depth > most)
                    {
                        most = depth;
                        axis = index;
                    }
                }

                Vector normal{0, 0, 0};

                normal[axis] = local[axis] >= 0 ? 1.0f : -1.0f;

                return normal;
            }
        }

        return scale(direction, -1);
    }

    std::optional<float> ray_shape(const Shape &shape, Vector origin, Vector direction)
    {
        switch (shape.kind)
        {
            case Kind::Sphere:
                return ray_sphere(origin, direction, shape.a, shape.radius);
            case Kind::Capsule:
                return ray_capsule(origin, direction, shape.a, shape.b, shape.radius);
            case Kind::Box:
                return ray_box(origin, direction, shape.a, shape.b);
        }

        return std::nullopt;
    }

    bool sphere_touches(const Shape &shape, Vector center, float radius)
    {
        Vector nearest;

        switch (shape.kind)
        {
            case Kind::Sphere:
                nearest = shape.a;
                break;
            case Kind::Capsule:
                nearest = nearest_on_segment(center, shape.a, shape.b);
                break;
            case Kind::Box:
                nearest = {std::clamp(center[0], shape.a[0] - shape.b[0], shape.a[0] + shape.b[0]), std::clamp(center[1], shape.a[1] - shape.b[1], shape.a[1] + shape.b[1]),
                           std::clamp(center[2], shape.a[2] - shape.b[2], shape.a[2] + shape.b[2])};
                return dot(sub(center, nearest), sub(center, nearest)) <= radius * radius;
        }

        float reach = radius + shape.radius;

        return dot(sub(center, nearest), sub(center, nearest)) <= reach * reach;
    }

    // A shape seen from above for a 2D test: a sphere is a circle, a capsule lies on the plane, a box is a rect as deep as the world
    Shape on_plane(Shape shape)
    {
        shape.a[2] = 0;
        shape.b[2] = shape.kind == Kind::Box ? kFlatDepth : 0;

        return shape;
    }

    // Two poses of a body can be blended when they have the same shapes
    bool same_shapes(const std::vector<Shape> &first, const std::vector<Shape> &second)
    {
        if (first.size() != second.size())
        {
            return false;
        }

        for (std::size_t index = 0; index < first.size(); index++)
        {
            if (first[index].kind != second[index].kind || first[index].part != second[index].part || first[index].flat != second[index].flat)
            {
                return false;
            }
        }

        return true;
    }

    bool ignored(const std::vector<std::string> &ignore, const std::string &id)
    {
        return std::ranges::find(ignore, id) != ignore.end();
    }
} // namespace

/**
 * Constructor
 */
History::History(int rate) : frames_(static_cast<std::size_t>(std::max(1, static_cast<int>(std::ceil(rate * kKeptSeconds)))) + 1)
{
}

/**
 * A new frame for a tick
 */
void History::begin(double time)
{
    const Frame *last = frame_at(0);
    Frame &frame = frames_[next_];

    // The bodies stay where they were until the code says something new about them
    if (last != nullptr && last != &frame)
    {
        frame.bodies = last->bodies;
        frame.shapes = last->shapes;
    }
    else
    {
        frame.bodies.clear();
        frame.shapes.clear();
    }

    frame.time = time;
    next_ = (next_ + 1) % frames_.size();
    count_ = std::min(count_ + 1, frames_.size());
}

/**
 * Record the shapes of a body in the frame of this tick
 */
bool History::record(const std::string &id, std::vector<Shape> shapes)
{
    if (count_ == 0)
    {
        return false;
    }

    Frame &frame = frames_[(next_ + frames_.size() - 1) % frames_.size()];
    auto found = std::ranges::find(frame.bodies, id, &Body::id);

    if (found == frame.bodies.end() && frame.bodies.size() >= static_cast<std::size_t>(kMaxBodies))
    {
        return false;
    }

    forget(id);

    frame.bodies.push_back({id, static_cast<uint16_t>(frame.shapes.size()), static_cast<uint8_t>(shapes.size())});
    frame.shapes.insert(frame.shapes.end(), shapes.begin(), shapes.end());

    return true;
}

/**
 * Leave a body out of this frame on
 */
void History::forget(const std::string &id)
{
    if (count_ == 0)
    {
        return;
    }

    Frame &frame = frames_[(next_ + frames_.size() - 1) % frames_.size()];
    auto found = std::ranges::find(frame.bodies, id, &Body::id);

    if (found == frame.bodies.end())
    {
        return;
    }

    // The shapes of the others move down into the gap
    uint16_t first = found->first;
    uint8_t count = found->count;

    frame.shapes.erase(frame.shapes.begin() + first, frame.shapes.begin() + first + count);
    frame.bodies.erase(found);

    for (Body &body : frame.bodies)
    {
        if (body.first > first)
        {
            body.first = static_cast<uint16_t>(body.first - count);
        }
    }
}

/**
 * The index of a part name
 */
std::optional<uint8_t> History::part_index(const std::string &name)
{
    auto found = std::ranges::find(part_names_, name);

    if (found != part_names_.end())
    {
        return static_cast<uint8_t>(found - part_names_.begin());
    }

    if (part_names_.size() >= static_cast<std::size_t>(kMaxPartNames))
    {
        return std::nullopt;
    }

    part_names_.push_back(name);

    return static_cast<uint8_t>(part_names_.size() - 1);
}

const std::string &History::part_name(uint8_t index) const
{
    return part_names_[index];
}

/**
 * Times of the frames
 */
double History::oldest() const
{
    const Frame *frame = count_ > 0 ? frame_at(count_ - 1) : nullptr;

    return frame != nullptr ? frame->time : 0;
}

double History::newest() const
{
    const Frame *frame = frame_at(0);

    return frame != nullptr ? frame->time : 0;
}

const History::Frame *History::frame_at(std::size_t age) const
{
    if (age >= count_)
    {
        return nullptr;
    }

    return &frames_[(next_ + frames_.size() * 2 - 1 - age) % frames_.size()];
}

/**
 * Where every body was at a time
 */
std::vector<Pose> History::at(double time) const
{
    std::vector<Pose> poses;
    const Frame *after = frame_at(0);

    if (after == nullptr)
    {
        return poses;
    }

    // The two frames around the time, a time outside the second takes the frame at its end
    const Frame *before = after;

    if (time < after->time)
    {
        before = after = frame_at(count_ - 1);

        for (std::size_t age = 1; age < count_; age++)
        {
            if (frame_at(age)->time <= time)
            {
                before = frame_at(age);
                after = frame_at(age - 1);
                break;
            }
        }
    }

    double span = after->time - before->time;
    float amount = span > 0 ? static_cast<float>(std::clamp((time - before->time) / span, 0.0, 1.0)) : 1.0f;
    const Frame *nearer = amount >= 0.5f ? after : before;
    const Frame *other = nearer == after ? before : after;

    for (const Body &body : nearer->bodies)
    {
        Pose pose{body.id, {nearer->shapes.begin() + body.first, nearer->shapes.begin() + body.first + body.count}};
        auto found = std::ranges::find(other->bodies, body.id, &Body::id);

        if (found != other->bodies.end())
        {
            std::vector<Shape> shapes(other->shapes.begin() + found->first, other->shapes.begin() + found->first + found->count);

            if (same_shapes(pose.shapes, shapes))
            {
                const std::vector<Shape> &from = nearer == before ? pose.shapes : shapes;
                const std::vector<Shape> &to = nearer == before ? shapes : pose.shapes;

                for (std::size_t index = 0; index < pose.shapes.size(); index++)
                {
                    pose.shapes[index].a = lerp(from[index].a, to[index].a, amount);
                    pose.shapes[index].b = lerp(from[index].b, to[index].b, amount);
                    pose.shapes[index].radius = from[index].radius + (to[index].radius - from[index].radius) * amount;
                }
            }
        }

        poses.push_back(std::move(pose));
    }

    return poses;
}

/**
 * The nearest shape a ray touches at a time
 */
std::optional<Hit> History::raycast(double time, Vector origin, Vector direction, float distance, const std::vector<std::string> &ignore) const
{
    return cast(time, origin, direction, distance, ignore, false);
}

/**
 * The nearest shape a ray on the plane of x and y touches at a time
 */
std::optional<Hit> History::raycast2d(double time, Vector origin, Vector direction, float distance, const std::vector<std::string> &ignore) const
{
    return cast(time, origin, direction, distance, ignore, true);
}

std::optional<Hit> History::cast(double time, Vector origin, Vector direction, float distance, const std::vector<std::string> &ignore, bool plane) const
{
    if (plane)
    {
        origin[2] = 0;
        direction[2] = 0;

        // A ray straight along z has no way to go on the plane
        if (dot(direction, direction) < kTiny)
        {
            return std::nullopt;
        }
    }

    direction = normalized(direction);

    std::optional<Hit> best;

    for (const Pose &pose : at(time))
    {
        if (ignored(ignore, pose.id))
        {
            continue;
        }

        for (const Shape &original : pose.shapes)
        {
            const Shape shape = plane ? on_plane(original) : original;
            auto t = ray_shape(shape, origin, direction);

            if (!t || *t > distance || (best && *t >= best->distance))
            {
                continue;
            }

            Vector point = add(origin, scale(direction, *t));

            best = Hit{pose.id, part_name(shape.part), point, normal_of(shape, point, direction), *t};
        }
    }

    return best;
}

/**
 * Every shape a sphere touches at a time
 */
std::vector<Touch> History::overlap(double time, Vector center, float radius, const std::vector<std::string> &ignore) const
{
    return touch(time, center, radius, ignore, false);
}

/**
 * Every shape a circle on the plane of x and y touches at a time
 */
std::vector<Touch> History::overlap2d(double time, Vector center, float radius, const std::vector<std::string> &ignore) const
{
    return touch(time, center, radius, ignore, true);
}

std::vector<Touch> History::touch(double time, Vector center, float radius, const std::vector<std::string> &ignore, bool plane) const
{
    std::vector<Touch> touches;

    if (plane)
    {
        center[2] = 0;
    }

    for (const Pose &pose : at(time))
    {
        if (ignored(ignore, pose.id))
        {
            continue;
        }

        for (const Shape &shape : pose.shapes)
        {
            if (sphere_touches(plane ? on_plane(shape) : shape, center, radius))
            {
                touches.push_back({pose.id, part_name(shape.part)});
            }
        }
    }

    return touches;
}

/**
 * What the frames hold
 */
std::size_t History::memory() const
{
    std::size_t bytes = frames_.capacity() * sizeof(Frame);

    for (const std::string &name : part_names_)
    {
        bytes += sizeof(name) + name.capacity();
    }

    for (const Frame &frame : frames_)
    {
        bytes += frame.bodies.capacity() * sizeof(Body) + frame.shapes.capacity() * sizeof(Shape);

        for (const Body &body : frame.bodies)
        {
            bytes += body.id.capacity();
        }
    }

    return bytes;
}

namespace
{
    // The room of the code, its history is in the room
    RoomLink &room_of(lua_State *state)
    {
        return *static_cast<RoomLink *>(lua_touserdata(state, lua_upvalueindex(1)));
    }

    History &history_of(lua_State *state)
    {
        return *room_of(state).room_history();
    }

    float finite(lua_State *state, double value, float limit, const char *what)
    {
        if (!std::isfinite(value) || std::abs(value) > limit)
        {
            luaL_errorL(state, "%s must be a number between -%g and %g", what, static_cast<double>(limit), static_cast<double>(limit));
        }

        return static_cast<float>(value);
    }

    // A vector of Luau, or a table with x, y and z
    Vector read_vector(lua_State *state, int index, const char *what)
    {
        index = lua_absindex(state, index);

        if (const float *vector = lua_tovector(state, index))
        {
            return {finite(state, vector[0], kMaxCoordinate, what), finite(state, vector[1], kMaxCoordinate, what), finite(state, vector[2], kMaxCoordinate, what)};
        }

        if (!lua_istable(state, index))
        {
            luaL_errorL(state, "%s must be a vector", what);
        }

        Vector result{};
        const char *names[3] = {"x", "y", "z"};

        for (int axis = 0; axis < 3; axis++)
        {
            lua_getfield(state, index, names[axis]);

            if (!lua_isnumber(state, -1))
            {
                luaL_errorL(state, "%s must be a vector", what);
            }

            result[axis] = finite(state, lua_tonumber(state, -1), kMaxCoordinate, what);
            lua_pop(state, 1);
        }

        return result;
    }

    // A point of a 2D game: a vector or a table with x and y, z is left out
    Vector read_point(lua_State *state, int index, const char *what)
    {
        index = lua_absindex(state, index);

        if (const float *vector = lua_tovector(state, index))
        {
            return {finite(state, vector[0], kMaxCoordinate, what), finite(state, vector[1], kMaxCoordinate, what), 0};
        }

        if (!lua_istable(state, index))
        {
            luaL_errorL(state, "%s must be a vector or a table with x and y", what);
        }

        Vector result{};
        const char *names[2] = {"x", "y"};

        for (int axis = 0; axis < 2; axis++)
        {
            lua_getfield(state, index, names[axis]);

            if (!lua_isnumber(state, -1))
            {
                luaL_errorL(state, "%s must be a vector or a table with x and y", what);
            }

            result[axis] = finite(state, lua_tonumber(state, -1), kMaxCoordinate, what);
            lua_pop(state, 1);
        }

        return result;
    }

    void push_vector(lua_State *state, Vector vector)
    {
        lua_pushvector(state, vector[0], vector[1], vector[2]);
    }

    float read_radius(lua_State *state, int shape, const char *part)
    {
        lua_getfield(state, shape, "radius");

        if (!lua_isnumber(state, -1))
        {
            luaL_errorL(state, "the part %s needs a radius", part);
        }

        float radius = finite(state, lua_tonumber(state, -1), kMaxRadius, "radius");

        lua_pop(state, 1);

        if (radius < 0)
        {
            luaL_errorL(state, "the radius of %s can't be below 0", part);
        }

        return radius;
    }

    // One part as the code writes it: {sphere = center, radius = r}, {capsule = {a, b}, radius = r} or {box = center, size = size}
    // A 2D game writes {circle = center, radius = r} or {rect = center, size = width and height}
    Shape read_shape(lua_State *state, History &history, const std::string &part, int shape)
    {
        if (!lua_istable(state, shape))
        {
            luaL_errorL(state, "the part %s must be a table like {sphere = position, radius = 0.3}", part.c_str());
        }

        auto index = history.part_index(part);

        if (!index)
        {
            luaL_errorL(state, "a room has %d part names at most", ansekai::plugins::history::kMaxPartNames);
        }

        Shape result;

        result.part = *index;

        lua_getfield(state, shape, "sphere");

        if (!lua_isnil(state, -1))
        {
            result.kind = Kind::Sphere;
            result.a = read_vector(state, -1, "sphere");
            lua_pop(state, 1);
            result.radius = read_radius(state, shape, part.c_str());

            return result;
        }

        lua_pop(state, 1);
        lua_getfield(state, shape, "capsule");

        if (!lua_isnil(state, -1))
        {
            if (!lua_istable(state, -1) || lua_tovector(state, -1) != nullptr)
            {
                luaL_errorL(state, "capsule must be two vectors, its ends");
            }

            result.kind = Kind::Capsule;
            lua_rawgeti(state, -1, 1);
            result.a = read_vector(state, -1, "capsule");
            lua_pop(state, 1);
            lua_rawgeti(state, -1, 2);
            result.b = read_vector(state, -1, "capsule");
            lua_pop(state, 2);
            result.radius = read_radius(state, shape, part.c_str());

            return result;
        }

        lua_pop(state, 1);
        lua_getfield(state, shape, "box");

        if (!lua_isnil(state, -1))
        {
            result.kind = Kind::Box;
            result.a = read_vector(state, -1, "box");
            lua_pop(state, 1);
            lua_getfield(state, shape, "size");

            if (lua_isnil(state, -1))
            {
                luaL_errorL(state, "the box %s needs a size", part.c_str());
            }

            Vector size = read_vector(state, -1, "size");

            lua_pop(state, 1);

            for (float &side : size)
            {
                side = std::abs(side) / 2;
            }

            result.b = size;

            return result;
        }

        lua_pop(state, 1);
        lua_getfield(state, shape, "circle");

        if (!lua_isnil(state, -1))
        {
            result.kind = Kind::Sphere;
            result.flat = true;
            result.a = read_point(state, -1, "circle");
            lua_pop(state, 1);
            result.radius = read_radius(state, shape, part.c_str());

            return result;
        }

        lua_pop(state, 1);
        lua_getfield(state, shape, "rect");

        if (!lua_isnil(state, -1))
        {
            result.kind = Kind::Box;
            result.flat = true;
            result.a = read_point(state, -1, "rect");
            lua_pop(state, 1);
            lua_getfield(state, shape, "size");

            if (lua_isnil(state, -1))
            {
                luaL_errorL(state, "the rect %s needs a size, its width and height", part.c_str());
            }

            Vector size = read_point(state, -1, "size");

            lua_pop(state, 1);
            result.b = {std::abs(size[0]) / 2, std::abs(size[1]) / 2, kFlatDepth};

            return result;
        }

        luaL_errorL(state, "the part %s needs a sphere, a capsule, a box, a circle or a rect", part.c_str());
    }

    void push_shapes(lua_State *state, const History &history, const std::vector<Shape> &shapes)
    {
        lua_createtable(state, 0, static_cast<int>(shapes.size()));

        for (const Shape &shape : shapes)
        {
            lua_createtable(state, 0, 2);

            switch (shape.kind)
            {
                case Kind::Sphere:
                    push_vector(state, shape.a);
                    lua_setfield(state, -2, shape.flat ? "circle" : "sphere");
                    lua_pushnumber(state, shape.radius);
                    lua_setfield(state, -2, "radius");
                    break;
                case Kind::Capsule:
                    lua_createtable(state, 2, 0);
                    push_vector(state, shape.a);
                    lua_rawseti(state, -2, 1);
                    push_vector(state, shape.b);
                    lua_rawseti(state, -2, 2);
                    lua_setfield(state, -2, "capsule");
                    lua_pushnumber(state, shape.radius);
                    lua_setfield(state, -2, "radius");
                    break;
                case Kind::Box:
                    push_vector(state, shape.a);
                    lua_setfield(state, -2, shape.flat ? "rect" : "box");
                    push_vector(state, shape.flat ? Vector{shape.b[0] * 2, shape.b[1] * 2, 0} : scale(shape.b, 2));
                    lua_setfield(state, -2, "size");
                    break;
            }

            lua_setfield(state, -2, history.part_name(shape.part).c_str());
        }
    }

    std::string read_id(lua_State *state, int index)
    {
        std::size_t length = 0;
        const char *text = luaL_checklstring(state, index, &length);

        if (length == 0 || length > kMaxIdSize)
        {
            luaL_errorL(state, "an id of the history is text of 1 to %d characters", static_cast<int>(kMaxIdSize));
        }

        return {text, length};
    }

    // The time a call looks at: the code asks for one, a player can't reach further back than its ping and the drawing delay of the SDK allow
    struct Lookup
    {
        double time;
        std::vector<std::string> ignore;
    };

    // A name or an id. A longer text than one can be names nothing, and a copy for every place that has it would only cost memory
    std::string text_of(lua_State *state, int index)
    {
        std::size_t length = 0;
        const char *text = lua_tolstring(state, index, &length);

        return length <= kMaxIdSize ? std::string(text, length) : "";
    }

    Lookup read_lookup(lua_State *state, int time_index, int options)
    {
        RoomLink &room = room_of(state);
        double now = room.room_time();
        double wanted = luaL_checknumber(state, time_index);
        double rewind = ansekai::plugins::history::kDefaultRewind;
        Lookup lookup;

        if (!std::isfinite(wanted))
        {
            luaL_errorL(state, "the time must be a number, like one from ansekai.room.time()");
        }

        if (!lua_isnoneornil(state, options))
        {
            luaL_checktype(state, options, LUA_TTABLE);

            lua_getfield(state, options, "maxRewind");

            if (!lua_isnil(state, -1))
            {
                rewind = std::clamp(luaL_checknumber(state, -1), 0.0, ansekai::plugins::history::kKeptSeconds);
            }

            lua_pop(state, 1);
            lua_getfield(state, options, "ignore");

            if (lua_isstring(state, -1))
            {
                lookup.ignore.push_back(text_of(state, -1));
            }
            else if (lua_istable(state, -1))
            {
                for (int item = 1; item <= 256; item++)
                {
                    lua_rawgeti(state, -1, item);

                    if (!lua_isstring(state, -1))
                    {
                        lua_pop(state, 1);
                        break;
                    }

                    lookup.ignore.push_back(text_of(state, -1));
                    lua_pop(state, 1);
                }
            }

            lua_pop(state, 1);
            lua_getfield(state, options, "player");

            if (lua_isstring(state, -1))
            {
                std::string player = text_of(state, -1);
                double delay = ansekai::plugins::history::kDefaultDelay;

                lua_getfield(state, options, "delay");

                if (!lua_isnil(state, -1))
                {
                    delay = std::clamp(luaL_checknumber(state, -1), 0.0, 0.5);
                }

                lua_pop(state, 1);

                // A player sees the others a delay behind and its shot comes half a ping late, the slack covers the jitter
                rewind = std::min(rewind, room.room_ping(player).value_or(0) + delay + ansekai::plugins::history::kRewindSlack);
                lookup.ignore.push_back(std::move(player));
            }

            lua_pop(state, 1);
        }

        lookup.time = std::clamp(wanted, now - rewind, now);

        return lookup;
    }

    int record(lua_State *state)
    {
        History &history = history_of(state);
        std::string id = read_id(state, 1);
        std::vector<Shape> shapes;

        luaL_checktype(state, 2, LUA_TTABLE);
        lua_pushnil(state);

        while (lua_next(state, 2) != 0)
        {
            if (lua_type(state, -2) != LUA_TSTRING)
            {
                luaL_errorL(state, "the parts of a body are named, like {head = ..., body = ...}");
            }

            if (shapes.size() >= static_cast<std::size_t>(ansekai::plugins::history::kMaxParts))
            {
                luaL_errorL(state, "a body has %d parts at most", ansekai::plugins::history::kMaxParts);
            }

            std::string part = text_of(state, -2);

            if (part.empty())
            {
                luaL_errorL(state, "the name of a part is text of 1 to %d characters", static_cast<int>(kMaxIdSize));
            }

            shapes.push_back(read_shape(state, history, part, lua_gettop(state)));
            lua_pop(state, 1);
        }

        // The same parts come in the same order every tick, so two frames can be blended
        std::ranges::sort(shapes, {}, &Shape::part);

        if (!history.record(id, std::move(shapes)))
        {
            luaL_errorL(state, "the history holds %d bodies at most", ansekai::plugins::history::kMaxBodies);
        }

        return 0;
    }

    int forget(lua_State *state)
    {
        history_of(state).forget(read_id(state, 1));

        return 0;
    }

    int cast(lua_State *state, bool plane)
    {
        History &history = history_of(state);
        Lookup lookup = read_lookup(state, 1, 5);
        Vector origin = plane ? read_point(state, 2, "origin") : read_vector(state, 2, "origin");
        Vector direction = plane ? read_point(state, 3, "direction") : read_vector(state, 3, "direction");
        float distance = lua_isnoneornil(state, 4) ? kMaxDistance : finite(state, luaL_checknumber(state, 4), kMaxDistance, "distance");
        auto hit = plane ? history.raycast2d(lookup.time, origin, direction, distance, lookup.ignore) : history.raycast(lookup.time, origin, direction, distance, lookup.ignore);

        if (!hit)
        {
            lua_pushnil(state);
            return 1;
        }

        lua_createtable(state, 0, 6);
        lua_pushstring(state, hit->id.c_str());
        lua_setfield(state, -2, "id");
        lua_pushstring(state, hit->part.c_str());
        lua_setfield(state, -2, "part");
        push_vector(state, hit->point);
        lua_setfield(state, -2, "point");
        push_vector(state, hit->normal);
        lua_setfield(state, -2, "normal");
        lua_pushnumber(state, hit->distance);
        lua_setfield(state, -2, "distance");
        lua_pushnumber(state, lookup.time);
        lua_setfield(state, -2, "at");

        return 1;
    }

    int raycast(lua_State *state)
    {
        return cast(state, false);
    }

    int raycast2d(lua_State *state)
    {
        return cast(state, true);
    }

    int touch(lua_State *state, bool plane)
    {
        History &history = history_of(state);
        Lookup lookup = read_lookup(state, 1, 4);
        Vector center = plane ? read_point(state, 2, "center") : read_vector(state, 2, "center");
        float radius = finite(state, luaL_checknumber(state, 3), kMaxRadius, "radius");
        auto touches = plane ? history.overlap2d(lookup.time, center, radius, lookup.ignore) : history.overlap(lookup.time, center, radius, lookup.ignore);

        lua_createtable(state, static_cast<int>(touches.size()), 0);

        for (std::size_t index = 0; index < touches.size(); index++)
        {
            lua_createtable(state, 0, 2);
            lua_pushstring(state, touches[index].id.c_str());
            lua_setfield(state, -2, "id");
            lua_pushstring(state, touches[index].part.c_str());
            lua_setfield(state, -2, "part");
            lua_rawseti(state, -2, static_cast<int>(index + 1));
        }

        return 1;
    }

    int overlap(lua_State *state)
    {
        return touch(state, false);
    }

    int overlap2d(lua_State *state)
    {
        return touch(state, true);
    }

    // Where one body was, or every body by its id
    int at(lua_State *state)
    {
        History &history = history_of(state);
        Lookup lookup = read_lookup(state, 1, 3);
        auto poses = history.at(lookup.time);

        if (!lua_isnoneornil(state, 2))
        {
            std::string id = read_id(state, 2);
            auto found = std::ranges::find(poses, id, &Pose::id);

            if (found == poses.end())
            {
                lua_pushnil(state);
            }
            else
            {
                push_shapes(state, history, found->shapes);
            }

            return 1;
        }

        lua_createtable(state, 0, static_cast<int>(poses.size()));

        for (const Pose &pose : poses)
        {
            push_shapes(state, history, pose.shapes);
            lua_setfield(state, -2, pose.id.c_str());
        }

        return 1;
    }

    int oldest(lua_State *state)
    {
        lua_pushnumber(state, history_of(state).oldest());

        return 1;
    }

    int newest(lua_State *state)
    {
        lua_pushnumber(state, history_of(state).newest());

        return 1;
    }
} // namespace

/**
 * Push the ansekai.history table
 */
void ansekai::plugins::history::open(lua_State *state, RoomLink &room)
{
    const std::pair<const char *, lua_CFunction> functions[] = {{"record", record}, {"forget", forget}, {"raycast", raycast},     {"overlap", overlap},
                                                                {"raycast2d", raycast2d}, {"overlap2d", overlap2d}, {"at", at}, {"oldest", oldest}, {"newest", newest}};

    lua_createtable(state, 0, static_cast<int>(std::size(functions)));

    for (const auto &[name, function] : functions)
    {
        lua_pushlightuserdata(state, &room);
        lua_pushcclosurek(state, function, name, 1, nullptr);
        lua_setfield(state, -2, name);
    }

    lua_setreadonly(state, -1, 1);
}
