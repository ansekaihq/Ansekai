#include "ansekai/core/text.hpp"

#include <cstdint>

namespace
{
    // The size of the UTF-8 letter at index, 0 when the bytes there aren't one: no overlong forms, no surrogates, nothing above U+10FFFF
    std::size_t letter_size(std::string_view text, std::size_t index)
    {
        auto byte = static_cast<unsigned char>(text[index]);
        std::size_t size = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : (byte >> 3) == 0x1E ? 4 : 0;

        if (size == 0 || text.size() - index < size)
        {
            return 0;
        }

        uint32_t point = size == 1 ? byte : byte & (0x7F >> size);

        for (std::size_t next = 1; next < size; next++)
        {
            auto part = static_cast<unsigned char>(text[index + next]);

            if ((part & 0xC0) != 0x80)
            {
                return 0;
            }

            point = (point << 6) | (part & 0x3F);
        }

        constexpr uint32_t kSmallest[] = {0, 0, 0x80, 0x800, 0x10000};

        return point < kSmallest[size] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF) ? 0 : size;
    }
} // namespace

/**
 * Whole letters only
 */
std::string ansekai::core::readable(std::string_view text)
{
    std::string out;

    out.reserve(text.size());

    for (std::size_t index = 0; index < text.size();)
    {
        std::size_t size = letter_size(text, index);

        if (size == 0 || text[index] == '\0')
        {
            out += "\xEF\xBF\xBD";
            index++;
            continue;
        }

        out.append(text, index, size);
        index += size;
    }

    return out;
}
