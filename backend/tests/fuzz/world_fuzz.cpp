#include "ansekai/worlds/shapes.hpp"
#include "ansekai/worlds/worlds.hpp"

#include "check.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

// The file of a world as anyone with a free account can save it from the panel. The first byte of the input picks what the rest is: the JSON before
// data that is fixed, floats for shapes and small indices for meshes, so the reader gets past its first checks; the JSON and the data with a line
// between them; or the whole file with its head. A file it takes must make shapes or fail with a message, the shapes it names together stay in
// their limits and in memory, and the file it writes back must read again the same
namespace
{
    std::string data()
    {
        std::string bytes;

        for (uint32_t index = 0; index < 512; index++)
        {
            float value = static_cast<float>(index % 9) * 0.5f - 2.0f;

            bytes.append(reinterpret_cast<const char *>(&value), sizeof(value));
        }

        for (uint32_t index = 0; index < 512; index++)
        {
            uint32_t vertex = index % 6;

            bytes.append(reinterpret_cast<const char *>(&vertex), sizeof(vertex));
        }

        return bytes;
    }

    std::string file(std::string_view json, std::string_view after)
    {
        std::string bytes = "AWLD";
        uint32_t format = 1;
        uint32_t length = static_cast<uint32_t>(json.size());

        bytes.append(reinterpret_cast<const char *>(&format), sizeof(format));
        bytes.append(reinterpret_cast<const char *>(&length), sizeof(length));
        bytes.append(json);
        bytes.resize((bytes.size() + 3) / 4 * 4, '\0');

        return bytes.append(after);
    }

    std::string file_of(std::string_view input)
    {
        static const std::string kData = data();
        char kind = input.empty() ? '\0' : input.front();
        std::string_view rest = input.substr(input.empty() ? 0 : 1);

        if (kind == 'w')
        {
            return std::string(rest);
        }

        if (kind == 'd')
        {
            std::size_t line = rest.find('\n');

            return line == std::string_view::npos ? file(rest, "") : file(rest.substr(0, line), rest.substr(line + 1));
        }

        return file(input, kData);
    }

    // What the bodies name together, the reader promised to keep it in these
    void within_limits(const ansekai::worlds::World &world)
    {
        uint64_t vertices = 0;
        uint64_t samples = 0;
        uint64_t points = 0;

        for (const auto &body : world.bodies)
        {
            vertices += body.vertices.count;
            samples += body.samples.count;
            points += body.points.count;
        }

        FUZZ_CHECK(world.triangles <= ansekai::worlds::kMaxTriangles && vertices <= ansekai::worlds::kMaxVertices);
        FUZZ_CHECK(samples <= ansekai::worlds::kMaxSamples && points <= ansekai::worlds::kMaxHullPoints);
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, std::size_t size)
{
    auto world = ansekai::worlds::parse(file_of({reinterpret_cast<const char *>(input), size}));

    if (!world)
    {
        FUZZ_CHECK(!world.error().empty());
        return 0;
    }

    within_limits(*world);

    auto built = ansekai::worlds::build(*world);

    FUZZ_CHECK(built || !built.error().empty());
    FUZZ_CHECK(!built || ansekai::worlds::memory(**built) <= ansekai::worlds::kMaxShapeMemory);

    auto again = ansekai::worlds::parse(ansekai::worlds::write(*world));

    FUZZ_CHECK(again && again->bodies.size() == world->bodies.size() && again->objects.size() == world->objects.size());

    return 0;
}
