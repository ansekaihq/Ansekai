#include "ansekai/worlds/shapes.hpp"
#include "ansekai/worlds/worlds.hpp"

#include "check.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

// The file of a world as anyone with a free account can save it from the panel: the input is its JSON, the data after it is fixed, floats for
// shapes and small indices for meshes, so the reader gets past its first checks. A file it takes must make shapes or fail with a message, and the
// file it writes back must read again the same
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

    std::string file(const uint8_t *json, std::size_t size)
    {
        static const std::string kData = data();
        std::string bytes = "AWLD";
        uint32_t format = 1;
        uint32_t length = static_cast<uint32_t>(size);

        bytes.append(reinterpret_cast<const char *>(&format), sizeof(format));
        bytes.append(reinterpret_cast<const char *>(&length), sizeof(length));
        bytes.append(reinterpret_cast<const char *>(json), size);
        bytes.resize((bytes.size() + 3) / 4 * 4, '\0');

        return bytes + kData;
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, std::size_t size)
{
    auto world = ansekai::worlds::parse(file(input, size));

    if (!world)
    {
        FUZZ_CHECK(!world.error().empty());
        return 0;
    }

    auto built = ansekai::worlds::build(*world);

    FUZZ_CHECK(built || !built.error().empty());

    auto again = ansekai::worlds::parse(ansekai::worlds::write(*world));

    FUZZ_CHECK(again && again->bodies.size() == world->bodies.size() && again->objects.size() == world->objects.size());

    return 0;
}
