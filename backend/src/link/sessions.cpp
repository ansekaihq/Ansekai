#include "ansekai/link/sessions.hpp"

#include <openssl/rand.h>

#include <stdexcept>
#include <utility>

/**
 * Usings
 */
using ansekai::link::Session;
using ansekai::link::SessionTable;

/**
 * Constants
 */
constexpr std::size_t kIdSize = 16;
constexpr std::size_t kMaxSessions = 100000;
constexpr std::size_t kMaxSessionsOfGame = kMaxSessions / 4; // The players of one game can't keep the players of the others out
constexpr uint64_t kWindow = 64;
constexpr std::chrono::minutes kIdleLimit(5);

namespace
{
    std::string random_bytes(std::size_t size)
    {
        std::string bytes(size, '\0');

        if (RAND_bytes(reinterpret_cast<unsigned char *>(bytes.data()), static_cast<int>(size)) != 1)
        {
            throw std::runtime_error("random failed");
        }

        return bytes;
    }
} // namespace

/**
 * Remember a counter
 */
bool Session::accept_counter(uint64_t counter)
{
    if (counter > highest)
    {
        uint64_t distance = counter - highest;

        seen = distance >= kWindow ? 0 : seen << distance;
        seen |= 1;
        highest = counter;

        return true;
    }

    uint64_t distance = highest - counter;

    if (counter == 0 || distance >= kWindow || (seen >> distance & 1) != 0)
    {
        return false;
    }

    seen |= uint64_t(1) << distance;

    return true;
}

/**
 * Create a session
 */
std::shared_ptr<Session> SessionTable::create(std::string game_id, Cipher cipher, bool ordered)
{
    auto session = std::make_shared<Session>();

    session->id = random_bytes(kIdSize);
    session->key = random_bytes(kKeySize);
    session->cipher = cipher;
    session->game_id = std::move(game_id);
    session->ordered = ordered;

    std::scoped_lock lock(mutex_);

    std::size_t &held = of_game_[session->game_id];

    if (sessions_.size() >= kMaxSessions || held >= kMaxSessionsOfGame)
    {
        if (held == 0)
        {
            of_game_.erase(session->game_id);
        }

        return nullptr;
    }

    held++;
    sessions_.emplace(session->id, session);

    return session;
}

/**
 * Get a session
 */
std::shared_ptr<Session> SessionTable::find(std::string_view id)
{
    std::scoped_lock lock(mutex_);

    auto session = sessions_.find(std::string(id));

    return session == sessions_.end() ? nullptr : session->second;
}

/**
 * Remove every session of a game
 */
void SessionTable::remove_game(const std::string &game_id)
{
    std::scoped_lock lock(mutex_);

    std::erase_if(sessions_, [&game_id](const auto &session) { return session.second->game_id == game_id; });
    of_game_.erase(game_id);
}

/**
 * Remove the sessions that stayed quiet too long
 */
void SessionTable::expire()
{
    auto oldest = std::chrono::steady_clock::now() - kIdleLimit;

    std::scoped_lock lock(mutex_);

    std::erase_if(sessions_, [this, oldest](const auto &session)
    {
        if (session.second->last_seen >= oldest)
        {
            return false;
        }

        forget(*session.second);
        return true;
    });
}

/**
 * Forget a session in the count of its game
 */
void SessionTable::forget(const Session &session)
{
    auto found = of_game_.find(session.game_id);

    if (found != of_game_.end() && --found->second == 0)
    {
        of_game_.erase(found);
    }
}
