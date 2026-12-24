#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace ansekai::core
{
    // The start of a text, never half a letter of it: JSON and the databases take only whole ones
    inline std::string start_of(std::string_view text, std::size_t most)
    {
        if (text.size() > most)
        {
            while (most > 0 && (static_cast<unsigned char>(text[most]) & 0xC0) == 0x80)
            {
                most--;
            }

            text = text.substr(0, most);
        }

        return std::string(text);
    }
} // namespace ansekai::core
