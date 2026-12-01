#include "ansekai/realtime/hub.hpp"

#include <chrono>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::realtime::Channel;
using ansekai::realtime::Hub;
using ansekai::realtime::Reader;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::size_t kMaxPaths = 32;
constexpr std::chrono::seconds kPlayerGrace(60); // A revoked token stops hearing after this

namespace
{
    int64_t ticks(Clock::time_point time)
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
    }
} // namespace

Channel::Channel(Hub &hub, uint64_t id, std::string game_id, Push push)
    : hub_(hub), id_(id), game_id_(std::move(game_id)), push_(std::move(push))
{
    hub_.open_++;

    std::scoped_lock lock(hub_.count_mutex_);
    hub_.by_game_[game_id_]++;
}

/**
 * Destructor
 */
Channel::~Channel()
{
    clear();
    hub_.open_--;

    std::scoped_lock lock(hub_.count_mutex_);

    if (auto found = hub_.by_game_.find(game_id_); found != hub_.by_game_.end() && --found->second <= 0)
    {
        hub_.by_game_.erase(found);
    }
}

/**
 * Listen to a path and everything under it
 */
bool Channel::subscribe(const std::string &path)
{
    std::scoped_lock lock(hub_.mutex_);

    if (paths_.contains(path))
    {
        return true;
    }

    if (paths_.size() >= kMaxPaths)
    {
        return false;
    }

    paths_.insert(path);
    hub_.games_[game_id_][path].insert_or_assign(id_, weak_from_this());

    return true;
}

/**
 * Stop listening to a path
 */
void Channel::unsubscribe(const std::string &path)
{
    std::scoped_lock lock(hub_.mutex_);

    if (paths_.erase(path) != 0)
    {
        hub_.remove(game_id_, path, id_);
    }
}

/**
 * Stop listening to everything
 */
void Channel::clear()
{
    std::scoped_lock lock(hub_.mutex_);

    for (const std::string &path : paths_)
    {
        hub_.remove(game_id_, path, id_);
    }

    paths_.clear();
}

/**
 * Say if the client showed a good token now
 */
void Channel::set_player(bool signed_in)
{
    player_until_ = signed_in ? ticks(Clock::now() + kPlayerGrace) : 0;
}

/**
 * Is the last good token recent enough
 */
bool Channel::is_player() const
{
    return ticks(Clock::now()) < player_until_;
}

/**
 * Create a channel for a game
 */
std::shared_ptr<Channel> Hub::channel(std::string game_id, Channel::Push push)
{
    std::scoped_lock lock(mutex_);

    return std::make_shared<Channel>(*this, next_id_++, std::move(game_id), std::move(push));
}

/**
 * Give a change to the channels of its path and of the paths above it
 */
int Hub::publish(const std::string &game_id, std::string_view path, Reader reader, const std::string &text)
{
    if (reader == Reader::Nobody)
    {
        return 0;
    }

    std::map<uint64_t, std::shared_ptr<Channel>> found;

    {
        std::scoped_lock lock(mutex_);

        auto game = games_.find(game_id);

        if (game == games_.end())
        {
            return 0;
        }

        auto collect = [&game, &found](const std::string &prefix)
        {
            auto listeners = game->second.find(prefix);

            if (listeners == game->second.end())
            {
                return;
            }

            for (const auto &[id, channel] : listeners->second)
            {
                if (auto alive = channel.lock())
                {
                    found.emplace(id, std::move(alive));
                }
            }
        };

        collect("");

        for (std::size_t slash = path.find('/'); slash != std::string_view::npos; slash = path.find('/', slash + 1))
        {
            collect(std::string(path.substr(0, slash)));
        }

        collect(std::string(path));
    }

    int reached = 0;

    // Outside of the lock, a channel that dies here takes the lock again
    for (const auto &[id, channel] : found)
    {
        if (reader == Reader::Anyone || channel->is_player())
        {
            channel->push_(text, false);
            reached++;
        }
    }

    return reached;
}

/**
 * Remove a listener
 */
void Hub::remove(const std::string &game_id, const std::string &path, uint64_t id)
{
    auto game = games_.find(game_id);

    if (game == games_.end())
    {
        return;
    }

    auto listeners = game->second.find(path);

    if (listeners == game->second.end())
    {
        return;
    }

    listeners->second.erase(id);

    if (listeners->second.empty())
    {
        game->second.erase(listeners);
    }

    if (game->second.empty())
    {
        games_.erase(game);
    }
}

/**
 * Get the hub of this process
 */
Hub &ansekai::realtime::hub()
{
    static Hub hub;

    return hub;
}

/**
 * Send text to the client of this channel
 */
void Channel::send(const std::string &text)
{
    push_(text, false);
}

void Channel::send_binary(const std::string &bytes)
{
    push_(bytes, true);
}

/**
 * How many clients have a live connection now
 */
int64_t Hub::open() const
{
    return open_;
}

/**
 * Live connections of each game
 */
std::unordered_map<std::string, int64_t> Hub::open_by_game()
{
    std::scoped_lock lock(count_mutex_);

    return by_game_;
}
