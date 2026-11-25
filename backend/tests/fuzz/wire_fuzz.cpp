#include "ansekai/wire/wire.hpp"

#include "check.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace
{
    // NaN is never equal to itself, a value with one can't be compared after a trip
    bool has_nan(const nlohmann::json &value)
    {
        if (value.is_number_float())
        {
            return std::isnan(value.get<double>());
        }

        // Going over a single value gives the value itself, only lists and maps have items
        if (!value.is_structured())
        {
            return false;
        }

        for (const auto &item : value)
        {
            if (has_nan(item))
            {
                return true;
            }
        }

        return false;
    }

    int depth_of(const nlohmann::json &value)
    {
        int deepest = 0;

        if (!value.is_structured())
        {
            return 0;
        }

        for (const auto &item : value)
        {
            deepest = std::max(deepest, depth_of(item));
        }

        return deepest + 1;
    }
} // namespace

// A message of a player in a room, the bytes are theirs
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *bytes, std::size_t size)
{
    std::string copy(reinterpret_cast<const char *>(bytes), size);
    std::string_view data(copy);

    // Skipping and reading agree on where a value ends and whether it is broken
    ansekai::wire::Reader skipper(data);
    std::string_view skipped;
    bool skips = skipper.skip(skipped);

    ansekai::wire::Reader reader(data);
    nlohmann::json value;
    bool reads = reader.json(value);

    FUZZ_CHECK(skips == reads);

    if (!reads)
    {
        return 0;
    }

    FUZZ_CHECK(skipper.offset() == reader.offset());
    FUZZ_CHECK(skipped == data.substr(0, reader.offset()));

    // A value that was read goes out and comes back the same, it is what a room keeps and sends on
    ansekai::wire::Writer writer;

    try
    {
        writer.json(value);
    }
    catch (const nlohmann::json::exception &)
    {
        // Text that isn't UTF-8 can't be JSON on its way out, the reader lets it in
        return 0;
    }

    // A vector is one value in bytes and a map as JSON, the deepest one goes out a level too deep and is refused like any other
    if (depth_of(value) > ansekai::wire::kMaxDepth)
    {
        return 0;
    }

    nlohmann::json again;
    ansekai::wire::Reader back(writer.bytes());

    FUZZ_CHECK(back.json(again) && back.done());
    FUZZ_CHECK(has_nan(value) || again == value);

    return 0;
}
