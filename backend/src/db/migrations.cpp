#include "anteiku/db/migrations.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

/**
 * Constants
 */
constexpr const char *kCreateTable = "CREATE TABLE IF NOT EXISTS schema_migrations ("
                                     "name TEXT PRIMARY KEY, "
                                     "applied_at TIMESTAMPTZ NOT NULL DEFAULT now())";

// Keeps two servers from running the same files at the same time
constexpr const char *kLock = "SELECT pg_advisory_lock(7262341)";
constexpr const char *kUnlock = "SELECT pg_advisory_unlock(7262341)";

/**
 * Run the files that didn't run yet
 */
void anteiku::db::run_migrations(Database &database, const std::string &folder)
{
    database.query(kLock);
    database.execute(kCreateTable);

    std::vector<std::filesystem::path> files;

    for (const auto &entry : std::filesystem::directory_iterator(folder))
    {
        if (entry.path().extension() == ".sql")
        {
            files.push_back(entry.path());
        }
    }

    std::ranges::sort(files);

    for (const auto &file : files)
    {
        std::string name = file.filename().string();

        if (!database.query("SELECT 1 FROM schema_migrations WHERE name = $1", {name}).empty())
        {
            continue;
        }

        std::ifstream input(file);
        std::stringstream sql;
        sql << input.rdbuf();

        // A file runs whole or not at all
        database.execute("BEGIN");

        try
        {
            database.execute(sql.str());
            database.query("INSERT INTO schema_migrations (name) VALUES ($1)", {name});
            database.execute("COMMIT");
        }
        catch (...)
        {
            database.execute("ROLLBACK");
            throw;
        }

        std::cout << "migration applied: " << name << std::endl;
    }

    database.query(kUnlock);
}
