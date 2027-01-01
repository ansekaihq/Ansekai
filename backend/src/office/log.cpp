#include "ansekai/office/log.hpp"

#include "ansekai/office/keeper.hpp"
#include "ansekai/office/tables.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/site.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::office::log::Head;
namespace alerts = ansekai::site::alerts;
namespace keeper = ansekai::office::keeper;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::seconds kNumberEvery(1);
constexpr int kLooksOff = 60;     // Looks until it tries to begin again, twice as many each time it has to turn itself off
constexpr int kMostDoubled = 5;
constexpr int kSlowSteps = 3;     // Steps one after the other that took too long
constexpr int kLostLooks = 3;     // Looks one after the other in which a line was lost, then something is wrong that a new shadow doesn't heal
constexpr int64_t kShortHours = 48; // The admins hear when the lines reach back less than this because there are too many
constexpr int64_t kMegabyte = 1024 * 1024;
constexpr const char *kPostgres = "/var/lib/postgresql"; // Where the distributions keep the database

namespace
{
    // What one server knows of its log while it runs, on one thread
    class Log
    {
    public:
        explicit Log(const ansekai::core::Config &config)
            : look_every_(config.log_minute_seconds), most_(config.log_megabytes * kMegabyte), spare_(config.log_spare_megabytes * kMegabyte), compare_every_(config.log_compare_seconds),
              files_(config.storage_path.empty() ? std::filesystem::path("storage") : std::filesystem::path(config.storage_path))
        {
        }

        // A machine that is slow for a moment is nothing. Something that always takes longer than it may would begin anew forever
        void step(Database &database, const std::stop_token &stop)
        {
            try
            {
                go_on(database, stop);
                slow_ = 0;
            }
            catch (const DatabaseError &error)
            {
                if (!error.out_of_time() || ++slow_ < kSlowSteps)
                {
                    throw;
                }

                slow_ = 0;
                turn_off(database, "More changed at once than it can take, or a table is too large for it", true);
            }
        }

    private:
        void go_on(Database &database, const std::stop_token &stop)
        {
            auto settings = ansekai::site::settings();

            // A node has no log and keeps nothing of one, and before the setup nobody knows what this server will be
            if (most_ == 0 || !settings->setup_done || settings->role == "node")
            {
                put_away(database);
                return;
            }

            // The lines come first: when they can't be taken away, the triggers aren't given more time below and stop writing by themselves
            if (on_ && !keeper::number(database))
            {
                return;
            }

            bool look = Clock::now() >= look_at_;

            if (look)
            {
                look_at_ = Clock::now() + look_every_;
                away_ = false;

                if (!look_around(database))
                {
                    return;
                }
            }

            if (!on_)
            {
                return;
            }

            // New shadows and compares take a while with many accounts, the lines of meanwhile get their numbers with each of them
            while (!stop.stop_requested() && Clock::now() < look_at_ && keeper::copy_one(database))
            {
            }

            if (look)
            {
                compare(database, stop);
                missed_ = tell_of_missed(database) || missed_;
                tell_of_lost();
            }
        }

        // Nothing here for a server without a log
        void put_away(Database &database)
        {
            if (away_ || Clock::now() < look_at_)
            {
                return;
            }

            look_at_ = Clock::now() + look_every_;
            on_ = false;

            keeper::end(database, ""); // Without a reason: nothing went wrong, and a server that begins a log after its setup has no news for anybody
            away_ = keeper::clear(database) && keeper::disarm(database);
        }

        // Once a minute: is there room, are the triggers there, was something lost. False when the log is off
        bool look_around(Database &database)
        {
            // It never begins on tables that still have to be emptied
            clear_ = clear_ && !keeper::clear(database);

            if (!on_ && (clear_ || rest_ > 0))
            {
                rest_ -= rest_ > 0 ? 1 : 0;
                return false;
            }

            int64_t free = free_bytes();
            bool there = on_ || !database.query("SELECT 1 FROM office.log_word WHERE until > '-infinity'").empty();

            // It begins only with room for all of it, and ends while the backup of the night still has some
            if (free < spare_ + (there ? 0 : most_))
            {
                turn_off(database, std::format("The disk has {} MB left", free / kMegabyte), true);
                return false;
            }

            tell_of_waiting(keeper::arm(database));

            auto room = keeper::sweep(database, most_);

            if (room.bytes > most_)
            {
                turn_off(database, std::format("It took {} MB of the disk, it may take {}", room.bytes / kMegabyte, most_ / kMegabyte), true);
                return false;
            }

            int64_t lost = keeper::lost(database); // Before the time is lengthened, it says since when

            if (!keeper::lengthen(database, look_every_) && keeper::begin(database, look_every_))
            {
                alerts::tell("The log of changes of " + ansekai::site::settings()->node_name + " is on again", "What changes from now on can be taken back with ansekai --undo");
            }

            on_ = true;

            if (lost > 0)
            {
                lost_ += lost;
                compare_before_ = "'" + *database.query("SELECT clock_timestamp()").front()[0] + "'::timestamptz";

                if (++lost_looks_ >= kLostLooks)
                {
                    turn_off(database, "Lines of it can't be written, the log of PostgreSQL says why", false);
                    return false;
                }
            }
            else
            {
                lost_looks_ = 0;
            }

            bool is_short = room.shortened && room.hours < kShortHours;

            if (is_short && !short_)
            {
                alerts::tell(std::format("The log of changes of {} reaches back only {} hours", ansekai::site::settings()->node_name, room.hours),
                             "So much changes that seven days have no room, most of it in the table " + room.most + ". Somebody may be doing it on purpose. ANSEKAI_LOG_MEGABYTES gives it more room");
            }

            short_ = is_short;

            return true;
        }

        // A table that stays busy for one look is nothing. One nobody can give a trigger has no log, and only somebody who looks at the database finds out why
        void tell_of_waiting(const std::vector<std::string> &waiting)
        {
            waiting_looks_ = waiting.empty() ? 0 : waiting_looks_ + 1;

            if (waiting_looks_ == kLooksOff)
            {
                std::cerr << "the log of changes waits for " << waiting.size() << " tables, " << waiting.front() << std::endl;
                alerts::tell("The log of changes of " + ansekai::site::settings()->node_name + " can't follow " + waiting.front().substr(0, waiting.front().find(':')),
                             "What changes there can't be taken back with ansekai --undo. It couldn't make its triggers for an hour, the log of the server says why");
            }
        }

        // A table that is compared says itself what differs. Use that only goes into the log when it goes leaves nothing to compare, and nobody would hear of it
        void tell_of_lost()
        {
            if (lost_ == 0 || !compare_before_.empty())
            {
                return;
            }

            if (!missed_)
            {
                alerts::tell("The log of changes of " + ansekai::site::settings()->node_name + " lost " + (lost_ == 1 ? "a line" : std::to_string(lost_) + " lines"),
                             "They couldn't be written, the log of PostgreSQL says why. No table that is compared differs, so something of overage_use, billing_servers or billing_spans went, or the change "
                             "itself didn't go through. ansekai --undo says for which time lines are missing");
            }

            lost_ = 0;
            missed_ = false;
        }

        bool tell_of_missed(Database &database)
        {
            auto missed = keeper::missed(database);

            for (const auto &[table, rows] : missed)
            {
                std::cerr << "the log of changes missed something in " << table << ", " << rows << " rows differ" << std::endl;
                alerts::tell(std::format("The log of changes missed something in the table {}", table),
                             std::format("{} rows weren't what the log says, on {}. Somebody changed them past it, by hand or with the triggers switched off, or a line couldn't be written. "
                                         "The log goes on from what is there now, what was changed that way can't be taken back with ansekai --undo",
                                         rows, ansekai::site::settings()->node_name));
            }

            return !missed.empty();
        }

        // The admins hear it once, also over a restart. A small disk that never had room for the log is no news twice
        void turn_off(Database &database, const std::string &why, bool clear)
        {
            on_ = false;
            rest_ = kLooksOff << std::min(offs_++, kMostDoubled);
            lost_looks_ = 0;
            lost_ = 0;
            clear_ = clear;
            std::cerr << "the log of changes is off: " << why << std::endl;

            if (keeper::end(database, why))
            {
                alerts::tell("The log of changes of " + ansekai::site::settings()->node_name + " is off",
                             why + ". Everything else goes on, but what changes from now on can't be taken back with ansekai --undo. It tries again by itself");
            }

            clear_ = clear_ && !keeper::clear(database);
        }

        // The tables against their shadows, once a night or right after something was lost
        void compare(Database &database, const std::stop_token &stop)
        {
            // Three at night by the clock of the database, a server that was off then does it when it is back
            std::string since = !compare_before_.empty()     ? compare_before_
                                : compare_every_.count() > 0 ? std::format("now() - interval '{} seconds'", compare_every_.count())
                                                             : "date_trunc('day', now() - interval '3 hours') + interval '3 hours'";

            for (const auto *table : keeper::not_compared(database, since))
            {
                if (stop.stop_requested() || Clock::now() >= look_at_)
                {
                    return;
                }

                keeper::compare(database, *table);
            }

            compare_before_.clear();
        }

        // Of the disk the database is on, and of the one with the files when they are apart
        int64_t free_bytes() const
        {
            int64_t free = INT64_MAX;

            for (const auto &folder : {std::filesystem::path(kPostgres), files_})
            {
                std::error_code error;
                auto space = std::filesystem::space(folder, error);

                if (!error)
                {
                    free = std::min(free, static_cast<int64_t>(space.available));
                }
            }

            return free;
        }

        std::chrono::seconds look_every_;
        int64_t most_;
        int64_t spare_;
        std::chrono::seconds compare_every_;
        std::filesystem::path files_;
        Clock::time_point look_at_{};
        bool on_ = false;
        bool clear_ = false;      // It is off and what it held still has to go
        bool away_ = false;       // Nothing of a log is left on a server that keeps none
        std::string compare_before_; // Tables that weren't compared since this moment are due at once, something was lost then
        int rest_ = 0;            // Looks left before it tries again
        int offs_ = 0;            // How often it turned itself off, each time it waits twice as long
        int slow_ = 0;
        int lost_looks_ = 0;
        int64_t lost_ = 0;        // Lines nobody heard of yet
        bool missed_ = false;     // A table said since then what it lacks
        int waiting_looks_ = 0;   // Looks one after the other in which a table got no triggers
        bool short_ = false;      // The admins heard that the lines don't reach back far
    };
} // namespace

/**
 * Where the log is
 */
Head ansekai::office::log::head(Database &database)
{
    auto rows = database.query("SELECT b.number, b.batch, b.chain FROM office.log_batches b, office.log_word w WHERE w.until > clock_timestamp() ORDER BY b.batch DESC LIMIT 1");

    return rows.empty() ? Head{} : Head{std::stoll(*rows.front()[0]), std::stoll(*rows.front()[1]), *rows.front()[2]};
}

/**
 * Keep the log until the stop
 */
void ansekai::office::log::run(std::stop_token stop, const core::Config &config)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    Log log(config);
    Clock::time_point told{};

    while (!wake.wait_for(lock, stop, kNumberEvery, [] { return false; }))
    {
        try
        {
            log.step(ansekai::db::thread_connection(), stop);
        }
        catch (const std::exception &error)
        {
            // Nothing is lost by it: the lines wait, and when it lasts the triggers stop writing by themselves
            if (Clock::now() - told >= std::chrono::minutes(1))
            {
                told = Clock::now();
                std::cerr << "the log of changes waits: " << error.what() << std::endl;
            }
        }
    }
}
