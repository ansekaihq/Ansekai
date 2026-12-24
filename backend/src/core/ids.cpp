#include "ansekai/core/ids.hpp"

/**
 * Is the text an id
 */
bool ansekai::core::is_uuid(std::string_view text)
{
    if (text.size() != 36)
    {
        return false;
    }

    for (std::size_t index = 0; index < text.size(); index++)
    {
        char letter = text[index];
        bool dash = index == 8 || index == 13 || index == 18 || index == 23;
        bool digit = (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f');

        if (dash ? letter != '-' : !digit)
        {
            return false;
        }
    }

    return true;
}
