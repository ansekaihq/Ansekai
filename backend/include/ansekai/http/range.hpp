#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace ansekai::http
{
    // A part of a body that a Range header asked for
    struct Range
    {
        uint64_t offset = 0;
        uint64_t length = 0;
    };

    // Read a Range header, empty means the whole body. It is invalid when nothing of the body lies in it, that gets a 416
    std::optional<Range> parse_range(std::string_view header, uint64_t size, bool &invalid);
} // namespace ansekai::http
