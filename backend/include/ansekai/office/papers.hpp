#pragma once

#include "ansekai/db/database.hpp"

#include <cstdint>

namespace ansekai::office
{
    // The number of the office, higher each time a main was put back. 1 while nothing was
    inline int64_t number(db::Database &)
    {
        return 1;
    }
} // namespace ansekai::office
