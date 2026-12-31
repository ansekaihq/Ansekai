#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <vector>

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

    // The Realtime Database costs by what goes in and out
    inline constexpr double kReadDollarsPerGb = 0.10;
    inline constexpr double kWriteDollarsPerGb = 0.20;

    // Only runs above what the plan includes
    inline constexpr double kDollarsPerMillionRuns = 0.20;

    // Mails over an address of ours. One over a mail server of the developer costs nothing
    inline constexpr double kDollarsPerThousandMails = 0.20;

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
        int64_t room_ticks = 0; // The part of the three above that rooms used, the bill makes no difference between them
        int64_t room_cpu_micros = 0;
        int64_t room_byte_seconds = 0;
        int64_t file_downloads = 0; // Bytes of files that went to game clients
        int64_t file_uploads = 0;
        int64_t mails = 0; // Only those over an address of ours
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
        void add_tick(const std::string &game_id, bool failed, int64_t micros, int64_t cpu_micros, bool counted = true, bool room = false);

        // Count the ticks that a room on another server ran for a game of this one, they come together
        void add_ticks(const std::string &game_id, int64_t ticks, int64_t errors, int64_t micros, int64_t cpu_micros);

        // Count bytes of files that game clients moved
        void add_files(const std::string &game_id, int64_t downloaded, int64_t uploaded);

        // Count a mail that went out over an address of ours
        void add_mail(const std::string &game_id);

        // Count the memory that a loop or a room held for some time
        void add_loop_memory(const std::string &game_id, int64_t byte_seconds, bool room = false);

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
    // What was used, counted before it has a price
    struct Use
    {
        double read = 0;
        double write = 0;
        double downloads = 0;
        double runs = 0;
        double plugin_cpu_micros = 0;
        double plugin_byte_seconds = 0;
        double ticks = 0;
        double loop_cpu_micros = 0;
        double loop_byte_seconds = 0;
        double mails = 0;

        // Put one next to another number by number
        template <typename Pair>
        Use with(const Use &other, Pair pair) const
        {
            return {pair(read, other.read),
                    pair(write, other.write),
                    pair(downloads, other.downloads),
                    pair(runs, other.runs),
                    pair(plugin_cpu_micros, other.plugin_cpu_micros),
                    pair(plugin_byte_seconds, other.plugin_byte_seconds),
                    pair(ticks, other.ticks),
                    pair(loop_cpu_micros, other.loop_cpu_micros),
                    pair(loop_byte_seconds, other.loop_byte_seconds),
                    pair(mails, other.mails)};
        }

        Use operator+(const Use &other) const;

        // What is more here than there, no number goes below zero
        Use above(const Use &other) const;

        // The larger of each number
        Use most(const Use &other) const;

        bool any() const;
        bool operator==(const Use &) const = default;
    };

    nlohmann::json use_json(const Use &use);
    Use use_from(const nlohmann::json &numbers);

    // What use costs alone, without a plan
    double dollars_of(const Use &use);

    // Which membership of a server its numbers are of: a server that joined again under its name counts from nothing
    enum class Life
    {
        Unknown, // From a build that signs nothing, only the time of the row tells
        Present,
        Ended
    };

    // What a server says it counted for an account in a month, and when it said so in milliseconds since 1970
    struct Told
    {
        Use use;
        int64_t at = 0;
        Life life = Life::Unknown;
        int64_t joined = 0; // When the present membership began
        bool sure = false;  // Every row that counts for it was read: gossip told which build it runs, or it is no member
        std::optional<Use> frozen = {}; // It went back to a build that signs nothing: what its signed row still says from before that
        std::optional<Use> at_most = {}; // The admin threw use away that the server took back since: nothing above this was seen
    };

    // What accounts used on each server in a month, by account and server, this server under its own name like any other. Whole is false while ScyllaDB doesn't
    // answer, only this server is in it then
    struct Measured
    {
        std::map<std::string, std::map<std::string, Told>> accounts;
        bool whole = true;
    };

    Measured measure(db::Database &database, const std::vector<std::string> &accounts, const std::string &month);

    // Until when each other server told everything it counted, in milliseconds since 1970: use of an account it has no number for is none until then.
    // Empty when ScyllaDB didn't answer. A member of an older build isn't in it. None is later than now, whatever its clock says
    std::optional<std::map<std::string, int64_t>> told_until();

    // What use costs on each server, in dollars: the runs of a plan are taken off, and with a multiplier above 1 the servers outside the free regions of the
    // account count at it, as those regions are now
    double price_of(db::Database &database, const std::string &account, const std::string &month, const std::map<std::string, Use> &servers, int64_t included_runs, double multiplier = 1);

    // What each game of an account on this server used in a month, deleted ones too, with what is still in the meter. Hold the flush of the meter for it
    std::map<std::string, Use> use_by_game(db::Database &database, const std::string &account, const std::string &month);

    struct MonthSpend
    {
        double total = 0;                     // Every game on every server, deleted ones too
        std::map<std::string, double> games; // Games of this server, what each used without the runs the plan includes, to share the overage by
    };

    // The month is like 2026-11, games on other servers count with what those told, the month that runs with what is still in the meter
    // Servers that are left out aren't in the total. A multiplier above 1 counts the use of servers outside the free regions at it: the first region each game picked, where it lives and this server
    MonthSpend month_spend(db::Database &database, const std::string &account, const std::string &month, int64_t included_runs, double multiplier = 1,
                           const std::set<std::string> &left_out = {});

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
    // When the others weren't heard for a while, only an even part of what was left when they last were, so a cut off server can't fill the plan alone
    // The limit is soft, writes on many servers at once can pass it by what they write before they see each other
    int64_t account_limit(db::Database &database, const std::string &user_id, std::string_view plan);

    // Do the saves of an account fit its cloud saves, saves are what PostgreSQL counts for it here: Player Data, Realtime Database and files
    // Saves come before the cache, its oldest keys on disk make room for them
    bool saves_fit(db::Database &database, const std::string &user_id, std::string_view plan, int64_t saves);

    // What an account keeps here and on every other server of the network
    AccountBytes account_totals(db::Database &database, const std::string &user_id);

    // An account that keeps more on all servers together than its plan has
    struct OverPlan
    {
        std::string account;
        std::string plan;
        int64_t kept = 0;
        int64_t limit = 0;
        std::map<std::string, int64_t> servers; // What it keeps on each
    };

    // All of them on the main, the furthest over first. Nothing of theirs is deleted, they can only save nothing that takes more room
    std::vector<OverPlan> over_plan(db::Database &database);

    // Tell the network what the accounts keep here and learn what they keep elsewhere, on the current thread until the stop
    // Every spend_every it also compares the use of the games here with their overage limits
    void share(std::stop_token stop, std::chrono::seconds spend_every);

    // When a round of sharing last went through, milliseconds since 1970, 0 when none did yet
    int64_t last_shared();

    // Add the route of /api/game/usage
    void add_routes(http::Router &router);
} // namespace ansekai::usage
