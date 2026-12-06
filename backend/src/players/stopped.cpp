#include "ansekai/players/stopped.hpp"

#include "ansekai/link/sessions.hpp"

#include <atomic>
#include <map>
#include <mutex>

/**
 * Usings
 */
using Clock = std::chrono::system_clock;

namespace
{
    std::mutex mutex;
    std::map<std::string, std::optional<Clock::time_point>, std::less<>> stopped; // Game, until when, empty for good
    std::atomic<ansekai::link::SessionTable *> sessions = nullptr;
} // namespace

/**
 * Watch the sessions of TCP and UDP
 */
void ansekai::players::watch_sessions(link::SessionTable &table)
{
    sessions = &table;
}

/**
 * Cut the clients of a game
 */
void ansekai::players::stop_clients(const std::string &game_id, std::optional<Clock::time_point> until)
{
    {
        std::scoped_lock lock(mutex);
        stopped[game_id] = until;
    }

    if (auto *table = sessions.load())
    {
        table->remove_game(game_id);
    }
}

/**
 * Let the clients of a game back
 */
void ansekai::players::resume_clients(const std::string &game_id)
{
    std::scoped_lock lock(mutex);

    stopped.erase(game_id);
}

/**
 * Are the clients of a game cut now
 */
bool ansekai::players::clients_stopped(const std::string &game_id)
{
    std::scoped_lock lock(mutex);
    auto found = stopped.find(game_id);

    if (found == stopped.end())
    {
        return false;
    }

    // A hold whose time passed lets the game go on, the next look finds nothing
    if (found->second && *found->second <= Clock::now())
    {
        stopped.erase(found);
        return false;
    }

    return true;
}

/**
 * Follow the hold of an account and the locks of its games
 */
void ansekai::players::follow_hold(db::Database &database, const std::string &owner_id)
{
    auto rows = database.query("SELECT g.id, u.status <> 'active' AND (u.status_until IS NULL OR u.status_until > now()), "
                               "COALESCE(extract(epoch FROM u.status_until)::bigint, 0), g.locked_at IS NOT NULL "
                               "FROM games g JOIN users u ON u.id = g.owner_id WHERE g.owner_id = $1 AND g.deleted_at IS NULL",
                               {owner_id});

    for (const auto &row : rows)
    {
        // A locked game stays cut for good, until its account has room for it
        if (*row[3] == "t")
        {
            stop_clients(*row[0]);
            continue;
        }

        if (*row[1] != "t")
        {
            resume_clients(*row[0]);
            continue;
        }

        int64_t until = std::stoll(*row[2]);

        stop_clients(*row[0], until == 0 ? std::nullopt : std::optional(Clock::time_point(std::chrono::seconds(until))));
    }
}
