#include "ansekai/rooms/matching.hpp"

#include "ansekai/rooms/rooms.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <mutex>
#include <tuple>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::minutes kGiveUp(2); // A player that waited this long without a room leaves the line, the SDK asks again

namespace
{
    struct Waiting
    {
        std::string player;
        Clock::time_point since;
    };

    // A line is the players of one game waiting for one template in one region
    using LineKey = std::tuple<std::string, std::string, std::string>;

    std::mutex mutex;
    std::map<LineKey, std::vector<Waiting>> lines;
    std::map<std::pair<std::string, std::string>, LineKey> waiting_players; // Game and player to the line it waits in

    void remove_player(const std::string &game_id, const std::string &player_id)
    {
        auto found = waiting_players.find({game_id, player_id});

        if (found == waiting_players.end())
        {
            return;
        }

        auto line = lines.find(found->second);

        if (line != lines.end())
        {
            std::erase_if(line->second, [&player_id](const Waiting &waiting) { return waiting.player == player_id; });

            if (line->second.empty())
            {
                lines.erase(line);
            }
        }

        waiting_players.erase(found);
    }
} // namespace

/**
 * Put a player in line
 */
std::expected<std::string, std::string> ansekai::rooms::matching::enter(Database &database, const std::string &game_id, const std::string &player_id,
                                                                        const std::string &template_name, const std::string &region)
{
    auto rows = database.query("SELECT live_version FROM room_templates WHERE game_id = $1 AND name = $2", {game_id, template_name});

    if (rows.empty())
    {
        return std::unexpected("template_not_found");
    }

    if (!rows.front()[0])
    {
        return std::unexpected("template_not_published");
    }

    auto regions = regions_of(database, game_id);
    std::string chosen = region.empty() ? regions.front() : region;

    if (std::ranges::find(regions, chosen) == regions.end())
    {
        return std::unexpected("region_not_allowed");
    }

    std::scoped_lock lock(mutex);

    // A player waits in one line at a time, asking again moves it and keeps its place when it is the same line
    LineKey key = {game_id, template_name, chosen};
    auto found = waiting_players.find({game_id, player_id});

    if (found != waiting_players.end() && found->second == key)
    {
        return chosen;
    }

    remove_player(game_id, player_id);
    lines[key].push_back({player_id, Clock::now()});
    waiting_players[{game_id, player_id}] = key;

    return chosen;
}

/**
 * Take a player out of line
 */
bool ansekai::rooms::matching::leave(const std::string &game_id, const std::string &player_id)
{
    std::scoped_lock lock(mutex);
    bool was = waiting_players.contains({game_id, player_id});

    remove_player(game_id, player_id);

    return was;
}

/**
 * Is the player in line
 */
bool ansekai::rooms::matching::waiting(const std::string &game_id, const std::string &player_id)
{
    std::scoped_lock lock(mutex);

    return waiting_players.contains({game_id, player_id});
}

/**
 * Open the rooms that are ready
 */
void ansekai::rooms::matching::run(Database &database)
{
    struct Group
    {
        LineKey key;
        std::vector<Waiting> players;
    };

    std::vector<Group> ready;

    {
        std::scoped_lock lock(mutex);

        for (auto line = lines.begin(); line != lines.end();)
        {
            auto &[game_id, template_name, region] = line->first;
            auto &waiting = line->second;

            std::erase_if(waiting, [&](const Waiting &entry)
            {
                bool old = Clock::now() - entry.since > kGiveUp;

                if (old)
                {
                    waiting_players.erase({game_id, entry.player});
                }

                return old;
            });

            if (waiting.empty())
            {
                line = lines.erase(line);
                continue;
            }

            auto rows = database.query("SELECT match_size, match_wait FROM room_templates WHERE game_id = $1 AND name = $2 AND live_version IS NOT NULL", {game_id, template_name});

            // The template went away or was taken back to a draft, its line is over
            if (rows.empty())
            {
                for (const Waiting &entry : waiting)
                {
                    waiting_players.erase({game_id, entry.player});
                }

                line = lines.erase(line);
                continue;
            }

            std::size_t size = std::stoul(*rows.front()[0]);
            auto wait = std::chrono::seconds(std::stoll(*rows.front()[1]));

            // Full rooms first, then the rest when the first of them waited long enough
            while (waiting.size() >= size || (!waiting.empty() && Clock::now() - waiting.front().since >= wait))
            {
                std::size_t taken = std::min(size, waiting.size());
                Group group{line->first, {}};

                for (std::size_t index = 0; index < taken; index++)
                {
                    group.players.push_back(waiting[index]);
                    waiting_players.erase({game_id, waiting[index].player});
                }

                waiting.erase(waiting.begin(), waiting.begin() + static_cast<std::ptrdiff_t>(taken));
                ready.push_back(std::move(group));
            }

            line = waiting.empty() ? lines.erase(line) : std::next(line);
        }
    }

    // Opening can call another server, the line isn't held for that
    for (const Group &group : ready)
    {
        auto &[game_id, template_name, region] = group.key;
        ansekai::rooms::Options options;

        for (const Waiting &entry : group.players)
        {
            options.players.push_back(entry.player);
        }

        options.region = region;

        auto opened = open(database, game_id, template_name, options);

        if (opened)
        {
            continue;
        }

        // A server that didn't answer, a region that updates or a full plan can change soon, the players keep their places until they give up
        if (opened.error() == "region_unavailable" || opened.error() == "region_updating" || opened.error() == "too_many_rooms")
        {
            std::scoped_lock lock(mutex);
            auto &line = lines[group.key];

            for (const Waiting &entry : group.players)
            {
                if (!waiting_players.contains({game_id, entry.player}))
                {
                    line.insert(line.begin(), entry);
                    waiting_players[{game_id, entry.player}] = group.key;
                }
            }

            std::ranges::sort(line, [](const Waiting &first, const Waiting &second) { return first.since < second.since; });
        }
        else
        {
            std::cerr << "matching couldn't open a room: " << opened.error() << std::endl;
        }
    }
}
