#pragma once

#include <string_view>

namespace ansekai::core
{
    // Is the text an id as this server writes them, in small letters. The database takes capitals for the same id, but what lives in memory
    // is found by its text: a second spelling of one id would be a second loop, room or player there
    bool is_uuid(std::string_view text);
} // namespace ansekai::core
