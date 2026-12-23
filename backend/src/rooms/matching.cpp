#include "ansekai/rooms/matching.hpp"

#include "ansekai/core/thread_pool.hpp"
#include "ansekai/rooms/rooms.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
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
constexpr std::size_t kMaxInLine = 5000;   // Players that wait for one template in one region
constexpr std::size_t kMaxOfGame = 10000;  // and in all lines of a game
constexpr int kOpensOfLine = 4;            // Rooms of one line that open at once
constexpr std::chrono::seconds kRest(2);   // A line whose game has no place for a room tries again after this
constexpr unsigned kOpeners = 16;
constexpr unsigned kOpenersOfGame = 2; // One for each region, a slow region doesn't hold up the others of its game

namespace
{
    struct Waiting
    {
        std::string player;
        Clock::time_point since;
    };

    // A line is the players of one game waiting for one template in one region
    using LineKey = std::tuple<std::string, std::string, std::string>;

    struct Line
    {
        std::deque<Waiting> waiting; // The first came first
        int opening = 0;             // Groups of it whose room opens now
        Clock::time_point rests_until{};
    };

    // Players whose room opens
    struct Group
    {
        LineKey key;
        std::vector<Waiting> players;
    };

    std::mutex mutex;
    std::map<LineKey, Line> lines;
    // The line a player waits in and since when: one that left and came back while a room opened for it is another one in line
    struct Place
    {
        LineKey key;
        Clock::time_point since;
    };

    std::map<std::pair<std::string, std::string>, Place> waiting_players; // By game and player

    void remove_player(const std::string &game_id, const std::string &player_id)
    {
        auto found = waiting_players.find({game_id, player_id});

        if (found == waiting_players.end())
        {
            return;
        }

        auto line = lines.find(found->second.key);

        if (line != lines.end())
        {
            std::erase_if(line->second.waiting, [&player_id](const Waiting &waiting) { return waiting.player == player_id; });

            if (line->second.waiting.empty() && line->second.opening == 0)
            {
                lines.erase(line);
            }
        }

        waiting_players.erase(found);
    }

    // Players of a game that wait, the lock is held
    std::size_t of_game(const std::string &game_id)
    {
        std::size_t players = 0;

        for (auto line = lines.lower_bound({game_id, "", ""}); line != lines.end() && std::get<0>(line->first) == game_id; ++line)
        {
            players += line->second.waiting.size();
        }

        return players;
    }

    // The room of a group is open, or it isn't: then its players are in front of their line again, unless they left it meanwhile
    void finish(const Group &group, bool opened, bool again)
    {
        std::scoped_lock lock(mutex);
        auto &[game_id, template_name, region] = group.key;
        Line &line = lines[group.key];

        line.opening--;
        line.rests_until = !opened && again ? Clock::now() + kRest : line.rests_until;

        for (auto entry = group.players.rbegin(); entry != group.players.rend(); ++entry)
        {
            auto found = waiting_players.find({game_id, entry->player});

            if (found == waiting_players.end() || found->second.key != group.key || found->second.since != entry->since)
            {
                continue;
            }

            if (!opened && again)
            {
                line.waiting.insert(std::ranges::upper_bound(line.waiting, entry->since, {}, &Waiting::since), *entry);
            }
            else
            {
                waiting_players.erase(found);
            }
        }
    }

    void open_for(const Group &group)
    {
        auto &[game_id, template_name, region] = group.key;
        bool again = false;
        bool opened = false;

        try
        {
            ansekai::rooms::Options options;

            for (const Waiting &entry : group.players)
            {
                options.players.push_back(entry.player);
            }

            options.region = region;

            auto room = ansekai::rooms::open(ansekai::db::thread_connection(), game_id, template_name, options);

            opened = room.has_value();

            // A server that didn't answer, a region that updates or a full plan can change soon, the players keep their places until they give up
            again = !opened && (room.error() == "region_unavailable" || room.error() == "region_updating" || room.error() == "too_many_rooms");

            if (!opened && !again)
            {
                std::cerr << "matching couldn't open a room: " << room.error() << std::endl;
            }
        }
        catch (const std::exception &error)
        {
            again = true;
            std::cerr << "matching couldn't open a room: " << error.what() << std::endl;
        }

        finish(group, opened, again);
    }

    ansekai::core::ThreadPool &openers()
    {
        static ansekai::core::ThreadPool pool(kOpeners, {.queue = 4096, .lane = 256, .group = 0, .running = kOpenersOfGame, .lane_running = 1});

        return pool;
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

    if (found != waiting_players.end() && found->second.key == key)
    {
        return chosen;
    }

    // A crowd that waits for a full game costs everyone, the SDK asks again in a while
    if (auto line = lines.find(key); (line != lines.end() && line->second.waiting.size() >= kMaxInLine) || of_game(game_id) >= kMaxOfGame)
    {
        return std::unexpected("line_full");
    }

    remove_player(game_id, player_id);
    auto now = Clock::now();

    lines[key].waiting.push_back({player_id, now});
    waiting_players[{game_id, player_id}] = {key, now};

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
    struct Wanted
    {
        std::size_t size = 0;
        std::chrono::seconds wait{0};
    };

    std::set<std::pair<std::string, std::string>> templates;

    {
        std::scoped_lock lock(mutex);

        for (auto line = lines.begin(); line != lines.end();)
        {
            const std::string &game_id = std::get<0>(line->first);

            std::erase_if(line->second.waiting, [&](const Waiting &entry)
            {
                bool old = Clock::now() - entry.since > kGiveUp;

                if (old)
                {
                    waiting_players.erase({game_id, entry.player});
                }

                return old;
            });

            if (line->second.waiting.empty() && line->second.opening == 0)
            {
                line = lines.erase(line);
                continue;
            }

            templates.emplace(game_id, std::get<1>(line->first));
            ++line;
        }
    }

    // The database is asked without the lock, players come and leave meanwhile
    std::map<std::pair<std::string, std::string>, std::optional<Wanted>> wanted;

    for (const auto &key : templates)
    {
        auto rows = database.query("SELECT match_size, match_wait FROM room_templates WHERE game_id = $1 AND name = $2 AND live_version IS NOT NULL", {key.first, key.second});

        wanted[key] = rows.empty() ? std::nullopt : std::optional(Wanted{std::stoul(*rows.front()[0]), std::chrono::seconds(std::stoll(*rows.front()[1]))});
    }

    std::vector<Group> ready;

    {
        std::scoped_lock lock(mutex);

        for (auto &[key, line] : lines)
        {
            auto &[game_id, template_name, region] = key;
            auto found = wanted.find({game_id, template_name});

            // A line that came a moment ago has its turn in the next round
            if (found == wanted.end())
            {
                continue;
            }

            // The template went away or was taken back to a draft, its line is over
            if (!found->second)
            {
                for (const Waiting &entry : line.waiting)
                {
                    waiting_players.erase({game_id, entry.player});
                }

                line.waiting.clear();
                continue;
            }

            // Full rooms first, then the rest when the first of them waited long enough; a few at once, and none for a moment after one found no place
            while (line.opening < kOpensOfLine && Clock::now() >= line.rests_until &&
                   (line.waiting.size() >= found->second->size || (!line.waiting.empty() && Clock::now() - line.waiting.front().since >= found->second->wait)))
            {
                auto taken = static_cast<std::ptrdiff_t>(std::min(found->second->size, line.waiting.size()));
                Group group{key, {line.waiting.begin(), line.waiting.begin() + taken}};

                line.waiting.erase(line.waiting.begin(), line.waiting.begin() + taken);
                line.opening++;
                ready.push_back(std::move(group));
            }
        }
    }

    // A room may open on a server that answers late: a game takes two of the threads for that at most, no beat of a room waits for it
    for (Group &group : ready)
    {
        auto shared = std::make_shared<Group>(std::move(group));

        if (!openers().submit({std::get<0>(shared->key) + " " + std::get<2>(shared->key), std::get<0>(shared->key)}, [shared] { open_for(*shared); }))
        {
            finish(*shared, false, true);
        }
    }
}
