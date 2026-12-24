#pragma once

#include "ansekai/db/database.hpp"

#include <chrono>
#include <string>

namespace ansekai::db
{
    // Run the .sql files of the folder that didn't run yet, in the order of their names; with none left it touches and waits for nothing
    // A file waits only a moment for a table somebody else holds, like the backup of the night, then lets the others through and tries again:
    // it gives up with the error of the last try once the time is up
    void run_migrations(Database &database, const std::string &folder, std::chrono::seconds wait_at_most);

    // Run them on their own, before a release takes over from the one that serves: `ansekai --migrate`, the database is the one of configure()
    // It connects again when PostgreSQL restarts under it. True when every file of the folder ran
    bool migrate(const std::string &folder, std::chrono::seconds wait_at_most);
} // namespace ansekai::db
