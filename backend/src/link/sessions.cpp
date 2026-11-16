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

    if (sessions_.size() >= kMaxSessions)
    {
        return nullptr;
    }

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
}

/**
 * Remove the sessions that stayed quiet too long
 */
void SessionTable::expire()
{
    auto oldest = std::chrono::steady_clock::now() - kIdleLimit;

    std::scoped_lock lock(mutex_);

    std::erase_if(sessions_, [oldest](const auto &session) { return session.second->last_seen < oldest; });
}
