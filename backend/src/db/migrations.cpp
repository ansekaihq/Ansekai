#include "ansekai/db/migrations.hpp"
#include "ansekai/office/keeper.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr const char *kCreateTable = "CREATE TABLE IF NOT EXISTS schema_migrations ("
                                     "name TEXT PRIMARY KEY, "
                                     "applied_at TIMESTAMPTZ NOT NULL DEFAULT now())";

// Keeps two servers from running the same files at the same time
constexpr const char *kLock = "SELECT pg_try_advisory_lock(7262341)";
constexpr const char *kUnlock = "SELECT pg_advisory_unlock(7262341)";

// PostgreSQL looks whether we are still there while a statement runs: a migration whose server was stopped would go on alone, with its locks
constexpr const char *kStayWithUs = "SET client_connection_check_interval = '5s'";

// Whoever waits for a table holds back everyone who comes after it, so nobody waits long at once
constexpr const char *kBegin = "BEGIN; SET LOCAL lock_timeout = '3s'; SET LOCAL statement_timeout = 0";

constexpr const char *kDependents = "2BP01";   // dependent_objects_still_exist
constexpr const char *kNotSupported = "0A000"; // feature_not_supported, the type of a column that a trigger names

constexpr std::chrono::hours kMigrationTimeout(24);     // A migration may rewrite a big table, it doesn't have the timeout of a request
constexpr std::chrono::seconds kTryAgain(2);
constexpr std::chrono::seconds kTellEvery(30);

namespace
{
    // Says why it waits now and then, not at every try
    class Patience
    {
    public:
        explicit Patience(std::chrono::seconds at_most) : deadline_(Clock::now() + at_most) {}

        // Wait a moment before the next try, false when the time is up
        bool wait(const std::string &why)
        {
            auto now = Clock::now();

            if (now + kTryAgain > deadline_)
            {
                return false;
            }

            if (now - told_ >= kTellEvery)
            {
                told_ = now;
                std::cout << "the migrations wait: " << why << std::endl;
            }

            std::this_thread::sleep_for(kTryAgain);
            return true;
        }

        std::chrono::seconds left() const
        {
            return std::chrono::duration_cast<std::chrono::seconds>(std::max(deadline_ - Clock::now(), Clock::duration::zero()));
        }

    private:
        Clock::time_point deadline_;
        Clock::time_point told_{};
    };

    // The files that didn't run yet, in the order of their names
    std::vector<std::filesystem::path> waiting_files(Database &database, const std::string &folder)
    {
        std::set<std::string> done;

        if (*database.query("SELECT to_regclass('schema_migrations') IS NOT NULL").front()[0] == "t")
        {
            for (const auto &row : database.query("SELECT name FROM schema_migrations"))
            {
                done.insert(*row[0]);
            }
        }

        std::vector<std::filesystem::path> files;

        for (const auto &entry : std::filesystem::directory_iterator(folder))
        {
            if (entry.path().extension() == ".sql" && !done.contains(entry.path().filename().string()))
            {
                files.push_back(entry.path());
            }
        }

        std::ranges::sort(files);

        return files;
    }

    std::string text_of(const std::filesystem::path &path)
    {
        std::ifstream input(path);
        std::stringstream sql;
        sql << input.rdbuf();

        // An empty file would count as done and never run again
        if (!input || sql.str().empty())
        {
            throw std::runtime_error("the migration " + path.string() + " can't be read");
        }

        return sql.str();
    }

    // The log of changes looks at the columns a table has: the triggers of one that just got others are made again with the file, nobody writes in between
    void follow_with_the_log(Database &database, const std::string &name)
    {
        database.execute("SAVEPOINT office_log");

        try
        {
            ansekai::office::keeper::follow_migration(database);
            database.execute("RELEASE SAVEPOINT office_log");
        }
        catch (const DatabaseError &error)
        {
            if (error.unavailable())
            {
                throw;
            }

            // No reason to stop a migration. The server looks at the triggers every minute and makes them again
            database.execute("ROLLBACK TO SAVEPOINT office_log");
            std::cerr << "the log of changes couldn't follow " << name << ": " << error.what() << std::endl;
        }
    }

    // A file runs whole or not at all
    void run_file(Database &database, const std::string &name, const std::string &sql, bool log_aside)
    {
        database.execute(kBegin);

        try
        {
            if (log_aside)
            {
                ansekai::office::keeper::step_aside(database);
            }

            database.execute(sql, kMigrationTimeout);
            follow_with_the_log(database, name);
            database.query("INSERT INTO schema_migrations (name) VALUES ($1)", {name});
            database.execute("COMMIT", kMigrationTimeout);
        }
        catch (...)
        {
            // A connection that broke undid the work by itself, the first error is the one that says why
            try
            {
                database.execute("ROLLBACK");
            }
            catch (const DatabaseError &)
            {
            }

            throw;
        }
    }
} // namespace

/**
 * Run the files that didn't run yet
 */
void ansekai::db::run_migrations(Database &database, const std::string &folder, std::chrono::seconds wait_at_most)
{
    // A server with nothing to run starts whoever holds the lock: another one may run the files of a newer release right now
    if (waiting_files(database, folder).empty())
    {
        return;
    }

    Patience patience(wait_at_most);

    try
    {
        database.execute(kStayWithUs);
    }
    catch (const DatabaseError &error)
    {
        // Not on every system PostgreSQL runs on
        if (error.unavailable())
        {
            throw;
        }
    }

    while (*database.query(kLock).front()[0] != "t")
    {
        if (!patience.wait("another server runs them"))
        {
            throw std::runtime_error("another server holds the lock of the migrations");
        }
    }

    database.execute(kCreateTable);

    // Read again under the lock, the other server may have run them
    for (const auto &file : waiting_files(database, folder))
    {
        std::string name = file.filename().string();
        std::string sql = text_of(file);
        bool log_aside = false;

        while (true)
        {
            try
            {
                run_file(database, name, sql, log_aside);
                break;
            }
            catch (const DatabaseError &error)
            {
                // The triggers of the log may name a column that this file takes away or gives another type. Only then they go first: it holds their tables
                if (!log_aside && (error.state() == kDependents || error.state() == kNotSupported))
                {
                    log_aside = true;
                    continue;
                }

                bool busy = error.too_slow() || error.deadlock();

                if (!busy || !patience.wait(name + " needs a table somebody else holds"))
                {
                    std::cerr << "migration failed: " << name << std::endl;
                    throw;
                }
            }
        }

        std::cout << "migration applied: " << name << std::endl;
    }

    database.query(kUnlock);
}

/**
 * Run them on their own
 */
bool ansekai::db::migrate(const std::string &folder, std::chrono::seconds wait_at_most)
{
    Patience patience(wait_at_most);

    while (true)
    {
        std::string why;

        try
        {
            run_migrations(thread_connection(), folder, patience.left());
            return true;
        }
        catch (const DatabaseError &error)
        {
            why = error.what();

            if (!error.unavailable())
            {
                std::cerr << why << std::endl;
                return false;
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << error.what() << std::endl;
            return false;
        }

        if (!patience.wait(why))
        {
            std::cerr << why << std::endl;
            return false;
        }
    }
}
