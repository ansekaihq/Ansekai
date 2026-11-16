#pragma once

#include "ansekai/db/database.hpp"

#include <string>

namespace ansekai::db
{
    // Run the .sql files of the folder that didn't run yet, in the order of their names
    void run_migrations(Database &database, const std::string &folder);
} // namespace ansekai::db
