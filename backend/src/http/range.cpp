#include "ansekai/http/range.hpp"

#include <algorithm>
#include <charconv>
#include <system_error>

/**
 * Read a Range header
 */
std::optional<ansekai::http::Range> ansekai::http::parse_range(std::string_view header, uint64_t size, bool &invalid)
{
    invalid = false;

    // Only one range, a header this server doesn't understand gets the whole file
    if (!header.starts_with("bytes=") || header.find(',') != std::string_view::npos)
    {
        return std::nullopt;
    }

    std::string_view spec = header.substr(6);
    std::size_t dash = spec.find('-');

    if (dash == std::string_view::npos)
    {
        return std::nullopt;
    }

    auto number = [](std::string_view text, uint64_t &value)
    {
        auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);

        return !text.empty() && error == std::errc() && end == text.data() + text.size();
    };

    uint64_t first = 0;
    uint64_t last = 0;
    std::string_view left = spec.substr(0, dash);
    std::string_view right = spec.substr(dash + 1);

    if (left.empty())
    {
        // The last bytes
        if (!number(right, last) || last == 0)
        {
            return std::nullopt;
        }

        last = std::min(last, size);

        if (size == 0)
        {
            invalid = true;
            return std::nullopt;
        }

        return Range{size - last, last};
    }

    if (!number(left, first) || (!right.empty() && (!number(right, last) || last < first)))
    {
        return std::nullopt;
    }

    if (first >= size)
    {
        invalid = true;
        return std::nullopt;
    }

    last = right.empty() ? size - 1 : std::min(last, size - 1);

    return Range{first, last - first + 1};
}
