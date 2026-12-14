#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <stop_token>
#include <string>
#include <unordered_map>

namespace ansekai::usage
{
    // A loop holds memory even when it does nothing, and that adds up with the number of games, so this is priced high on purpose
    // Plugins pay the same for the memory of a run, for as long as it runs
    inline constexpr double kDollarsPerMegabyteMinute = 0.00005;

    // Loops and plugins pay for the time the CPU really ran, waiting for the database is free
    inline constexpr double kDollarsPerCpuSecond = 0.00002;

    // Every step of a loop, a faster tick rate costs more
    inline constexpr double kDollarsPerMillionTicks = 0.05;

    // Files cost by what leaves the server, keeping them is inside the plan
    inline constexpr double kFileDownloadDollarsPerGb = 0.08;

    struct Traffic
    {
        int64_t read = 0;
        int64_t write = 0;
        int64_t runs = 0;   // Runs of plugins
        int64_t errors = 0;
        int64_t micros = 0; // Time inside the code of plugins
        int64_t cpu_micros = 0; // Time the CPU really ran for plugins
        int64_t run_byte_seconds = 0; // Memory that plugin runs held, over time
        int64_t ticks = 0;  // Steps of loops
        int64_t tick_errors = 0;
        int64_t tick_micros = 0;
        int64_t tick_cpu_micros = 0;
        int64_t loop_byte_seconds = 0; // Memory that loops held, over time
        int64_t file_downloads = 0; // Bytes of files that went to game clients
        int64_t file_uploads = 0;
    };

    // Counts in memory, a change reaches many listeners and each of them can't cost a database write
    class Meter
    {
    public:
        // Count bytes that went to game clients
        void add_read(const std::string &game_id, int64_t bytes);

        // Count bytes that were written
        void add_write(const std::string &game_id, int64_t bytes);

        // Count a run of a plugin
        void add_run(const std::string &game_id, bool failed, int64_t micros, int64_t cpu_micros, int64_t byte_seconds);

        // Count a step of a loop or of a room, an event of a room costs its time but isn't a tick
        void add_tick(const std::string &game_id, bool failed, int64_t micros, int64_t cpu_micros, bool counted = true);

        // Count the ticks that a room on another server ran for a game of this one, they come together
        void add_ticks(const std::string &game_id, int64_t ticks, int64_t errors, int64_t micros, int64_t cpu_micros);

        // Count bytes of files that game clients moved
        void add_files(const std::string &game_id, int64_t downloaded, int64_t uploaded);

        // Count the memory that a loop held for some time
        void add_loop_memory(const std::string &game_id, int64_t byte_seconds);

        // Get what isn't in the database yet
        Traffic pending(const std::string &game_id);

        // Move the counts to the database, they stay here if that fails
        void flush(db::Database &database);

        // Held while reading the database and pending() together, a flush in between would show a count in neither or in both
        std::unique_lock<std::mutex> hold_flush();

    private:
        std::mutex mutex_;
        std::mutex flush_mutex_; // Taken before mutex_
        std::unordered_map<std::string, Traffic> games_;
    };

    // Get the meter of this process
    Meter &meter();

    // The use of an account in a month, in dollars
    struct MonthSpend
    {
        double total = 0;                     // Every game on every server, deleted ones too
        double extra = 0;                     // The part of it from regions above the free ones, at the multiplier
        std::map<std::string, double> games; // Games of this server, what each used without the runs the plan includes, to share the overage by
    };

    // The month is like 2026-11, games on other servers count with what they told ScyllaDB, the month that runs with what is still in the meter
    // A multiplier above 1 counts the use of servers outside the free regions at it: the first region each game picked, where it lives and this server
    MonthSpend month_spend(db::Database &database, const std::string &account, const std::string &month, int64_t included_runs, double multiplier = 1);

    // Does a write fit the plan, it runs after the write inside its transaction, a write that makes things smaller always fits
    bool fits_plan(db::Database &database, const std::string &game_id, int64_t old_bytes, int64_t new_bytes);

    // Bytes an account keeps, or may keep
    struct AccountBytes
    {
        int64_t storage; // Player Data, Realtime Database and the cache on disk
        int64_t files;   // Files of Storage

        // The cloud saves hold all of it together
        int64_t total() const
        {
            return storage + files;
        }
    };

    // The cloud saves an account may keep on this server: its plan less what it keeps on the other servers of the network
    // When ScyllaDB stopped answering, only an even part of what was left when it last did, so a cut off server can't fill the plan alone
    // The limit is soft, writes on many servers at once can pass it by what they write before they see each other
    int64_t account_limit(db::Database &database, const std::string &user_id, std::string_view plan);

    // Do the saves of an account fit its cloud saves, saves are what PostgreSQL counts for it here: Player Data, Realtime Database and files
    // Saves come before the cache, its oldest keys on disk make room for them
    bool saves_fit(db::Database &database, const std::string &user_id, std::string_view plan, int64_t saves);

    // What an account keeps here and on every other server of the network
    AccountBytes account_totals(db::Database &database, const std::string &user_id);

    // Tell the network what the accounts keep here and learn what they keep elsewhere, on the current thread until the stop
    // Every spend_every it also compares the use of the games here with their overage limits
    void share(std::stop_token stop, std::chrono::seconds spend_every);

    // When a round of sharing last went through, milliseconds since 1970, 0 when none did yet
    int64_t last_shared();

    // Add the route of /api/game/usage
    void add_routes(http::Router &router);
} // namespace ansekai::usage
