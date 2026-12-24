#include "ansekai/worlds/worlds.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <set>

/**
 * Usings
 */
using ansekai::worlds::Body;
using ansekai::worlds::Part;
using ansekai::worlds::ShapeType;
using ansekai::worlds::Motion;
using ansekai::worlds::World;
using ansekai::worlds::WorldObject;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kMagic = "AWLD";
constexpr uint32_t kFormat = 1;
constexpr std::size_t kHeaderSize = 12;
constexpr float kMaxCoordinate = 100000; // Jolt keeps floats, a level further out than 100 km loses its millimeters
constexpr float kMaxExtent = 10000;
constexpr float kMaxStep = 1000;
constexpr float kMaxFriction = 10;
constexpr std::size_t kMaxNameSize = 128;
constexpr std::size_t kMaxSourceText = 100;

namespace
{
    uint32_t read_u32(std::string_view bytes, std::size_t at)
    {
        uint32_t value = 0;

        std::memcpy(&value, bytes.data() + at, sizeof(value)); // Little endian, like every machine the server runs on

        return value;
    }

    // Reading stops at the first problem, the error names the body and the field
    class Reader
    {
    public:
        Reader(const std::string &data, std::size_t index) : data_(data), where_(std::format("bodies[{}]", index))
        {
        }

        std::optional<std::string> error;

        float number(const json &body, const char *name, float low, float high, std::optional<float> fallback = std::nullopt)
        {
            auto field = body.find(name);

            if (field == body.end() && fallback)
            {
                return *fallback;
            }

            if (field == body.end() || !field->is_number())
            {
                fail(std::format("{} needs a number", name));
                return 0;
            }

            double value = field->get<double>();

            if (!std::isfinite(value) || value < low || value > high)
            {
                fail(std::format("{} must be between {} and {}", name, low, high));
                return 0;
            }

            return static_cast<float>(value);
        }

        // A size can't be zero, Jolt makes no shape of nothing
        float size(const json &body, const char *name)
        {
            float value = number(body, name, 0, kMaxExtent);

            if (!error && value <= 0)
            {
                fail(std::format("{} must be more than 0", name));
            }

            return value;
        }

        template <std::size_t Count>
        std::array<float, Count> numbers(const json &body, const char *name, float low, float high, std::optional<std::array<float, Count>> fallback = std::nullopt)
        {
            std::array<float, Count> values{};
            auto field = body.find(name);

            if (field == body.end() && fallback)
            {
                return *fallback;
            }

            if (field == body.end() || !field->is_array() || field->size() != Count)
            {
                fail(std::format("{} needs {} numbers", name, Count));
                return values;
            }

            for (std::size_t index = 0; index < Count; index++)
            {
                const json &item = (*field)[index];
                double value = item.is_number() ? item.get<double>() : NAN;

                if (!std::isfinite(value) || value < low || value > high)
                {
                    fail(std::format("{} must hold numbers between {} and {}", name, low, high));
                    return values;
                }

                values[index] = static_cast<float>(value);
            }

            return values;
        }

        // A part of the data with values of four bytes, each value of the size of the stride
        Part part(const json &body, const char *name, std::size_t stride)
        {
            auto field = body.find(name);
            Part part;

            if (field == body.end() || !field->is_object())
            {
                fail(std::format("{} needs an offset and a count", name));
                return part;
            }

            // A JSON that can't change only finds its keys: [] of a key it hasn't reads past the end of its map
            auto offset = field->find("offset");
            auto count = field->find("count");

            if (offset == field->end() || count == field->end() || !offset->is_number_unsigned() || !count->is_number_unsigned())
            {
                fail(std::format("{} needs an offset and a count", name));
                return part;
            }

            part.offset = offset->get<uint64_t>();
            part.count = count->get<uint64_t>();

            if (part.offset % 4 != 0 || part.count > data_.size() / stride || part.offset > data_.size() - part.count * stride)
            {
                fail(std::format("{} is outside of the data", name));
            }

            return part;
        }

        // Every float of a part finite and inside the limit
        void check_floats(const Part &part, std::size_t per_value, float limit, const char *name)
        {
            for (uint64_t index = 0; index < part.count * per_value && !error; index++)
            {
                float value = 0;

                std::memcpy(&value, data_.data() + part.offset + index * 4, sizeof(value));

                if (!std::isfinite(value) || std::fabs(value) > limit)
                {
                    fail(std::format("{} has a number that isn't finite or is beyond {}", name, limit));
                }
            }
        }

        void fail(const std::string &problem)
        {
            if (!error)
            {
                error = where_ + ": " + problem;
            }
        }

    private:
        const std::string &data_;
        std::string where_;
    };

    std::optional<ShapeType> shape_type(std::string_view name)
    {
        constexpr std::array<std::pair<std::string_view, ShapeType>, 7> kTypes = {{{"box", ShapeType::Box},
                                                                                    {"sphere", ShapeType::Sphere},
                                                                                    {"capsule", ShapeType::Capsule},
                                                                                    {"cylinder", ShapeType::Cylinder},
                                                                                    {"convex", ShapeType::Convex},
                                                                                    {"mesh", ShapeType::Mesh},
                                                                                    {"heightfield", ShapeType::Heightfield}}};

        for (const auto &[text, type] : kTypes)
        {
            if (text == name)
            {
                return type;
            }
        }

        return std::nullopt;
    }

    std::string_view type_name(ShapeType type)
    {
        switch (type)
        {
        case ShapeType::Box:
            return "box";
        case ShapeType::Sphere:
            return "sphere";
        case ShapeType::Capsule:
            return "capsule";
        case ShapeType::Cylinder:
            return "cylinder";
        case ShapeType::Convex:
            return "convex";
        case ShapeType::Mesh:
            return "mesh";
        case ShapeType::Heightfield:
            return "heightfield";
        }

        return "box";
    }

    // What the bodies of a file name together, counted before a body is looked at closer: a small file can name the same data thousands of times
    struct Totals
    {
        uint64_t triangles = 0;
        uint64_t vertices = 0;
        uint64_t points = 0;
        uint64_t samples = 0;
    };

    // Add to a total, false when it is over
    bool add(Reader &read, uint64_t &total, uint64_t count, uint64_t limit, const char *what)
    {
        total += count;

        if (!read.error && total > limit)
        {
            read.fail(std::format("the {} than {}", what, limit));
        }

        return !read.error;
    }

    std::expected<Body, std::string> read_body(const json &item, std::size_t index, const std::string &data, Totals &totals)
    {
        Reader read(data, index);
        Body body;

        if (!item.is_object())
        {
            return std::unexpected(std::format("bodies[{}] must be an object", index));
        }

        if (auto name = item.find("name"); name != item.end())
        {
            if (!name->is_string() || name->get<std::string>().size() > kMaxNameSize)
            {
                return std::unexpected(std::format("bodies[{}]: name must be text of {} bytes at most", index, kMaxNameSize));
            }

            body.name = name->get<std::string>();
        }

        body.position = read.numbers<3>(item, "position", -kMaxCoordinate, kMaxCoordinate);
        body.rotation = read.numbers<4>(item, "rotation", -2, 2, std::array<float, 4>{0, 0, 0, 1});
        body.friction = read.number(item, "friction", 0, kMaxFriction, 0.6f);
        body.restitution = read.number(item, "restitution", 0, 1, 0.0f);

        // An exporter writes a rotation of floats, it is near 1 long and made exactly 1 here
        float length = std::sqrt(body.rotation[0] * body.rotation[0] + body.rotation[1] * body.rotation[1] + body.rotation[2] * body.rotation[2] +
                                 body.rotation[3] * body.rotation[3]);

        if (!read.error && std::fabs(length - 1) > 0.01f)
        {
            read.fail("rotation must be a quaternion of length 1");
        }

        for (float &part : body.rotation)
        {
            part = read.error ? part : part / length;
        }

        auto shape = item.find("shape");
        std::optional<ShapeType> type;

        if (shape != item.end() && shape->is_object())
        {
            if (auto kind = shape->find("type"); kind != shape->end() && kind->is_string())
            {
                type = shape_type(kind->get<std::string>());
            }
        }

        if (!type)
        {
            read.fail("shape needs a type of box, sphere, capsule, cylinder, convex, mesh or heightfield");
            return std::unexpected(*read.error);
        }

        body.type = *type;

        switch (body.type)
        {
        case ShapeType::Box:
            body.half_extents = read.numbers<3>(*shape, "halfExtents", 0, kMaxExtent);

            if (!read.error && (body.half_extents[0] <= 0 || body.half_extents[1] <= 0 || body.half_extents[2] <= 0))
            {
                read.fail("halfExtents must be more than 0");
            }

            break;
        case ShapeType::Sphere:
            body.radius = read.size(*shape, "radius");
            break;
        case ShapeType::Capsule:
        case ShapeType::Cylinder:
            body.radius = read.size(*shape, "radius");
            body.half_height = read.size(*shape, "halfHeight");
            break;
        case ShapeType::Convex:
            body.points = read.part(*shape, "points", 12);

            if (!read.error && (body.points.count < 4 || body.points.count > ansekai::worlds::kMaxConvexPoints))
            {
                read.fail(std::format("points must be 4 to {}", ansekai::worlds::kMaxConvexPoints));
            }

            if (add(read, totals.points, body.points.count, ansekai::worlds::kMaxHullPoints, "convex shapes have more points"))
            {
                read.check_floats(body.points, 3, kMaxExtent, "points");
            }

            break;
        case ShapeType::Mesh:
        {
            body.vertices = read.part(*shape, "vertices", 12);
            body.indices = read.part(*shape, "indices", 4);

            if (!read.error && (body.vertices.count < 3 || body.indices.count < 3 || body.indices.count % 3 != 0))
            {
                read.fail("a mesh needs 3 vertices and its indices in threes");
            }

            if (!add(read, totals.vertices, body.vertices.count, ansekai::worlds::kMaxVertices, "meshes have more vertices") ||
                !add(read, totals.triangles, body.indices.count / 3, ansekai::worlds::kMaxTriangles, "meshes have more triangles"))
            {
                break;
            }

            read.check_floats(body.vertices, 3, kMaxCoordinate, "vertices");

            for (uint64_t at = 0; at < body.indices.count && !read.error; at++)
            {
                uint32_t vertex = read_u32(data, body.indices.offset + at * 4);

                if (vertex >= body.vertices.count)
                {
                    read.fail(std::format("indices name vertex {} of {}", vertex, body.vertices.count));
                }
            }

            break;
        }
        case ShapeType::Heightfield:
        {
            json size = shape->value("size", json());

            // Jolt cuts a heightfield in blocks of 2 and needs 2 of them
            if (!size.is_number_unsigned() || size.get<uint64_t>() < 4 || size.get<uint64_t>() > ansekai::worlds::kMaxHeightfieldSize)
            {
                read.fail(std::format("size must be 4 to {}", ansekai::worlds::kMaxHeightfieldSize));
                break;
            }

            body.size = size.get<uint32_t>();
            body.samples = read.part(*shape, "samples", 4);
            body.scale = read.numbers<3>(*shape, "scale", 0, kMaxStep);

            if (!read.error && body.samples.count != static_cast<uint64_t>(body.size) * body.size)
            {
                read.fail("samples must be size x size");
            }

            if (!read.error && (body.scale[0] <= 0 || body.scale[1] <= 0 || body.scale[2] <= 0))
            {
                read.fail("scale must be more than 0");
            }

            if (add(read, totals.samples, body.samples.count, ansekai::worlds::kMaxSamples, "heightfields have more samples"))
            {
                read.check_floats(body.samples, 1, kMaxCoordinate, "samples");
            }

            break;
        }
        }

        if (read.error)
        {
            return std::unexpected(*read.error);
        }

        return body;
    }

    // An object that moves: the shape and the place of a body, its key, how it moves and its mass
    std::expected<WorldObject, std::string> read_object(const json &item, std::size_t index, const std::string &data, Totals &totals, std::set<std::string> &keys)
    {
        std::string what = std::format("objects[{}]", index);
        auto body = read_body(item, index, data, totals);

        if (!body)
        {
            // The checks of a body name it by its list, this one is another
            std::string error = body.error();

            return std::unexpected(error.starts_with("bodies[") ? "objects" + error.substr(6) : error);
        }

        if (body->type == ShapeType::Mesh || body->type == ShapeType::Heightfield)
        {
            return std::unexpected(what + ": a mesh or a heightfield can't move, give it a box, sphere, capsule, cylinder or convex shape");
        }

        WorldObject object;
        auto key = item.find("key");

        object.body = std::move(*body);

        if (key == item.end() || !key->is_string() || key->get<std::string>().empty() || key->get<std::string>().size() > ansekai::worlds::kMaxKeySize ||
            !std::ranges::all_of(key->get<std::string>(), [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || letter == '-' || letter == '_'; }))
        {
            return std::unexpected(std::format("{}: key must be 1 to {} letters, digits, - and _", what, ansekai::worlds::kMaxKeySize));
        }

        object.key = key->get<std::string>();

        if (!keys.insert(object.key).second)
        {
            return std::unexpected(std::format("{}: key {} is the key of another object", what, object.key));
        }

        if (auto motion = item.find("motion"); motion != item.end())
        {
            if (!motion->is_string() || (*motion != "dynamic" && *motion != "kinematic"))
            {
                return std::unexpected(what + ": motion must be dynamic or kinematic");
            }

            object.motion = *motion == "kinematic" ? Motion::Kinematic : Motion::Dynamic;
        }

        if (auto mass = item.find("mass"); mass != item.end())
        {
            if (!mass->is_number() || !std::isfinite(mass->get<double>()) || mass->get<double>() < 0.01 || mass->get<double>() > 100000)
            {
                return std::unexpected(what + ": mass must be 0.01 to 100000 kilograms");
            }

            object.mass = mass->get<float>();
        }

        return object;
    }

    void put_u32(std::string &bytes, uint32_t value)
    {
        bytes.append(reinterpret_cast<const char *>(&value), sizeof(value));
    }

    json part_json(const Part &part)
    {
        return {{"offset", part.offset}, {"count", part.count}};
    }

    json body_json(const Body &body)
    {
        json shape = {{"type", type_name(body.type)}};

        switch (body.type)
        {
        case ShapeType::Box:
            shape["halfExtents"] = body.half_extents;
            break;
        case ShapeType::Sphere:
            shape["radius"] = body.radius;
            break;
        case ShapeType::Capsule:
        case ShapeType::Cylinder:
            shape["radius"] = body.radius;
            shape["halfHeight"] = body.half_height;
            break;
        case ShapeType::Convex:
            shape["points"] = part_json(body.points);
            break;
        case ShapeType::Mesh:
            shape["vertices"] = part_json(body.vertices);
            shape["indices"] = part_json(body.indices);
            break;
        case ShapeType::Heightfield:
            shape["samples"] = part_json(body.samples);
            shape["size"] = body.size;
            shape["scale"] = body.scale;
            break;
        }

        json item = {{"position", body.position}, {"rotation", body.rotation}, {"friction", body.friction}, {"restitution", body.restitution}, {"shape", shape}};

        if (!body.name.empty())
        {
            item["name"] = body.name;
        }

        return item;
    }
} // namespace

/**
 * Read and check a file
 */
std::expected<World, std::string> ansekai::worlds::parse(std::string_view file)
{
    if (file.size() > kMaxFileSize)
    {
        return std::unexpected(std::format("the file is bigger than {} MB", kMaxFileSize >> 20));
    }

    if (file.size() < kHeaderSize || file.substr(0, 4) != kMagic)
    {
        return std::unexpected("this isn't the file of a world");
    }

    if (uint32_t format = read_u32(file, 4); format != kFormat)
    {
        return std::unexpected(std::format("format {} of a world isn't known here, this server reads format {}", format, kFormat));
    }

    uint32_t json_size = read_u32(file, 8);

    if (json_size > file.size() - kHeaderSize)
    {
        return std::unexpected("the JSON of the file is cut off");
    }

    std::size_t data_start = (kHeaderSize + json_size + 3) / 4 * 4;

    if (data_start > file.size())
    {
        return std::unexpected("the file ends before its data");
    }

    json document = ansekai::core::parse_json(file.substr(kHeaderSize, json_size));

    if (!document.is_object() || !document["bodies"].is_array())
    {
        return std::unexpected("the JSON of the file needs a list of bodies");
    }

    if (document["bodies"].size() > kMaxBodies)
    {
        return std::unexpected(std::format("a world has {} bodies at most", kMaxBodies));
    }

    World world;
    Totals totals;

    world.data = std::string(file.substr(data_start));

    for (std::size_t index = 0; index < document["bodies"].size(); index++)
    {
        auto body = read_body(document["bodies"][index], index, world.data, totals);

        if (!body)
        {
            return std::unexpected(body.error());
        }

        world.bodies.push_back(std::move(*body));
    }

    world.triangles = totals.triangles;

    // The objects that move, a world of part 1 has none
    if (auto objects = document.find("objects"); objects != document.end())
    {
        if (!objects->is_array() || objects->size() > kMaxObjects)
        {
            return std::unexpected(std::format("objects must be a list of {} at most", kMaxObjects));
        }

        std::set<std::string> keys;

        for (std::size_t index = 0; index < objects->size(); index++)
        {
            auto object = read_object((*objects)[index], index, world.data, totals, keys);

            if (!object)
            {
                return std::unexpected(object.error());
            }

            world.objects.push_back(std::move(*object));
        }
    }

    // Where it came from, only for the panel to show
    if (auto source = document.find("source"); source != document.end() && source->is_object())
    {
        for (const char *key : {"engine", "version", "scene"})
        {
            if (auto value = source->find(key); value != source->end() && value->is_string() && value->get<std::string>().size() <= kMaxSourceText)
            {
                world.source[key] = *value;
            }
        }
    }

    return world;
}

/**
 * Make the file of a world
 */
std::string ansekai::worlds::write(const World &world)
{
    json bodies = json::array();
    json objects = json::array();

    for (const Body &body : world.bodies)
    {
        bodies.push_back(body_json(body));
    }

    for (const WorldObject &object : world.objects)
    {
        json item = body_json(object.body);

        item["key"] = object.key;
        item["motion"] = object.motion == Motion::Kinematic ? "kinematic" : "dynamic";
        item["mass"] = object.mass;
        objects.push_back(item);
    }

    json document = {{"bodies", bodies}, {"source", world.source}};

    if (!objects.empty())
    {
        document["objects"] = objects;
    }

    std::string text = document.dump();
    std::string file(kMagic);

    put_u32(file, kFormat);
    put_u32(file, static_cast<uint32_t>(text.size()));
    file += text;
    file.append((4 - file.size() % 4) % 4, '\0');
    file += world.data;

    return file;
}

/**
 * The name of the file of a version in Kura
 */
std::string ansekai::worlds::object_name(const std::string &game_id, const std::string &hash)
{
    return "worlds/" + ansekai::db::id(game_id) + "/" + hash;
}
