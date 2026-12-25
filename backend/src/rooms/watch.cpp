#include "ansekai/rooms/watch.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/network.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <map>
#include <mutex>
#include <vector>

/**
 * Usings
 */
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::milliseconds kRound(20);
constexpr std::chrono::seconds kWantedFor(30);   // A member reads its copies every few seconds, one that stopped is forgotten after this
constexpr unsigned kThreads = 8;                // Members that are told at once
constexpr std::size_t kMaxWaiting = 4096;        // Changes for one member, past this it misses some and its next read finds them

namespace
{
    struct Member
    {
        std::map<std::string, std::map<std::string, Clock::time_point>> paths; // By game, then path
        std::map<std::string, json> waiting;                                    // Changes to send, by game
    };

    std::mutex mutex;
    std::map<std::string, Member> members;
    std::atomic<int64_t> last_stamp{0};

    // Tell every member that keeps a copy of the topic, the caller says which topics match
    template <typename Matches>
    void tell(const std::string &game_id, Matches matches, const json &change)
    {
        std::scoped_lock lock(mutex);

        for (auto &[name, member] : members)
        {
            auto game = member.paths.find(game_id);

            if (game == member.paths.end())
            {
                continue;
            }

            for (const auto &[topic, until] : game->second)
            {
                if (until < Clock::now() || !matches(topic))
                {
                    continue;
                }

                json &waiting = member.waiting[game_id];

                if (waiting.size() < kMaxWaiting)
                {
                    waiting.push_back(change);
                }

                break;
            }
        }
    }

    bool related(const std::string &path, const std::string &other)
    {
        auto under = [](const std::string &child, const std::string &parent)
        {
            return parent.empty() || child == parent || (child.size() > parent.size() && child.starts_with(parent) && child[parent.size()] == '/');
        };

        return under(path, other) || under(other, path);
    }
} // namespace

/**
 * A member keeps a copy of a topic
 */
void ansekai::rooms::watch::want(const std::string &member, const std::string &game_id, const std::string &topic)
{
    std::scoped_lock lock(mutex);

    members[member].paths[game_id][topic] = Clock::now() + kWantedFor;
}

/**
 * A number that only grows
 */
int64_t ansekai::rooms::watch::stamp()
{
    // Microseconds of the clock, so a home that started again goes on above what it gave before
    int64_t now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    int64_t last = last_stamp.load();

    while (!last_stamp.compare_exchange_weak(last, std::max(last + 1, now)))
    {
    }

    return std::max(last + 1, now);
}

/**
 * A path changed
 */
void ansekai::rooms::watch::changed(const std::string &game_id, const realtime::Change &change)
{
    json sent = {{"kind", "realtime"}, {"revision", change.revision}, {"path", change.path}, {"value", change.value ? ansekai::core::stored_json(*change.value) : json(nullptr)}, {"deleted", !change.value}};

    tell(game_id, [&change](const std::string &topic) { return topic.starts_with("realtime ") && related(change.path, topic.substr(9)); }, sent);
}

/**
 * A key of Player Data changed
 */
void ansekai::rooms::watch::data_changed(const std::string &game_id, const std::string &player, const std::string &key, const std::optional<std::string> &value)
{
    // After the transaction: a write that was undone never reaches a copy
    ansekai::realtime::after_commit([game_id, player, key, value]
    {
        json sent = {{"kind", "data"}, {"stamp", stamp()}, {"player", player}, {"key", key}, {"value", value ? ansekai::core::stored_json(*value) : json(nullptr)}, {"deleted", !value}};

        tell(game_id, [&player](const std::string &topic) { return topic == "data " + player; }, sent);
    });
}

/**
 * A key of the Cache changed
 */
void ansekai::rooms::watch::cache_changed(const std::string &game_id, const std::string &player, const std::string &key, const std::optional<std::string> &value)
{
    json sent = {{"kind", "cache"}, {"stamp", stamp()}, {"player", player}, {"key", key}, {"value", value ? ansekai::core::stored_json(*value) : json(nullptr)}, {"deleted", !value}};

    tell(game_id, [&](const std::string &topic) { return topic == "cache " + key + " " + player; }, sent);
}

/**
 * Send the changes
 */
void ansekai::rooms::watch::run(std::stop_token stop)
{
    std::mutex wait_mutex;
    std::condition_variable_any wake;
    std::unique_lock wait_lock(wait_mutex);
    ansekai::core::ThreadPool pool(kThreads, ansekai::core::PoolLimits{.queue = 4096, .lane = 64, .running = 1});

    while (!wake.wait_for(wait_lock, stop, kRound, [] { return false; }))
    {
        std::vector<std::tuple<std::string, std::string, json>> sends;

        {
            std::scoped_lock lock(mutex);

            for (auto member = members.begin(); member != members.end();)
            {
                for (auto &[game, changes] : member->second.waiting)
                {
                    sends.emplace_back(member->first, game, std::move(changes));
                }

                member->second.waiting.clear();

                for (auto &[game, paths] : member->second.paths)
                {
                    std::erase_if(paths, [](const auto &entry) { return entry.second < Clock::now(); });
                }

                std::erase_if(member->second.paths, [](const auto &entry) { return entry.second.empty(); });
                member = member->second.paths.empty() ? members.erase(member) : std::next(member);
            }
        }

        for (auto &[member, game, changes] : sends)
        {
            if (changes.empty() || !ansekai::network::homes::may_ask(member))
            {
                continue;
            }

            // One member after the other would let a slow one hold up the rest. The changes of a game stay in their order, and the games of a member take turns:
            // one that changes all the time fills only its own line.
            // A change that didn't arrive is found by the next read of the copy
            static_cast<void>(pool.submit(ansekai::core::Lane{member + "\n" + game, member}, [member, game, changes = std::move(changes)]
            {
                try
                {
                    for (const json &part : ansekai::rooms::network::parts(changes))
                    {
                        auto answer = ansekai::rooms::network::call(member, "/api/network/rooms/changed", {{"game", game}, {"changes", part}});

                        ansekai::network::homes::asked(member, answer || answer.error().status != 0);

                        if (!answer)
                        {
                            break;
                        }
                    }
                }
                catch (const std::exception &error)
                {
                    std::cerr << "telling " << member << " of changes failed: " << error.what() << std::endl;
                }
            }));
        }
    }
}
