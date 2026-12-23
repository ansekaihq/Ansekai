#include "ansekai/link/sessions.hpp"

#include "ansekai/limits/limits.hpp"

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
constexpr std::size_t kMaxSessions = 200000;
constexpr std::size_t kMaxSessionsOfGame = kMaxSessions / 10; // The players of a few games can't keep the players of the others out
constexpr std::size_t kMaxSessionsOfAddress = 512;            // And nobody fills the table from one address, a school has fewer players
constexpr uint64_t kWindow = 64;
constexpr std::chrono::minutes kIdleLimit(5);
constexpr std::chrono::seconds kFirstPacket(30); // A session without a packet after this belongs to nobody
constexpr uint32_t kMaxAhead = 32;               // Messages that may come before the one whose turn it is
constexpr std::size_t kMaxWaitingBytes = 64 * 1024;
constexpr std::size_t kMaxResponses = 64;
constexpr std::size_t kMaxResponseBytes = 128 * 1024;
constexpr std::size_t kMaxHeld = 256 * 1024 * 1024; // Of all sessions together, above it nothing more waits
constexpr std::chrono::seconds kWaitForTurn(10);    // A client sends a lost message again long before this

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
 * Give back what the session kept
 */
Session::~Session()
{
    if (held)
    {
        *held -= waiting_bytes + response_bytes;
    }
}

/**
 * Keep a message until its turn
 */
bool Session::wait(uint32_t id, std::string text)
{
    std::size_t size = text.size();

    if (id - next_id > kMaxAhead || waiting_bytes + size > kMaxWaitingBytes || *held + size > kMaxHeld)
    {
        return false;
    }

    if (waiting.empty())
    {
        waiting_since = std::chrono::steady_clock::now();
    }

    if (waiting.try_emplace(id, std::move(text)).second)
    {
        waiting_bytes += size;
        *held += size;
    }

    return true;
}

/**
 * Take the message whose turn it is
 */
std::optional<std::string> Session::take_next()
{
    auto next = waiting.find(next_id);

    if (next == waiting.end())
    {
        return std::nullopt;
    }

    std::string text = std::move(next->second);

    waiting.erase(next);
    waiting_bytes -= text.size();
    *held -= text.size();
    waiting_since = std::chrono::steady_clock::now();

    return text;
}

/**
 * Keep an answer
 */
void Session::keep_answer(uint32_t id, std::string answer)
{
    auto [kept, added] = responses.try_emplace(id);

    response_bytes += answer.size() - kept->second.size();
    *held += answer.size() - kept->second.size();
    kept->second = std::move(answer);

    // This one stays whatever its size, the client may not have it yet; without an order it can be older than the others
    while (responses.size() > 1 && (responses.size() > kMaxResponses || response_bytes > kMaxResponseBytes || *held > kMaxHeld))
    {
        auto oldest = responses.begin()->first == id ? std::next(responses.begin()) : responses.begin();

        response_bytes -= oldest->second.size();
        *held -= oldest->second.size();
        responses.erase(oldest);
    }
}

/**
 * Let go what waits for a message that doesn't come
 */
void Session::give_up_waiting(std::chrono::steady_clock::time_point now)
{
    if (waiting.empty() || !running.empty() || now - waiting_since < kWaitForTurn)
    {
        return;
    }

    *held -= waiting_bytes;
    waiting_bytes = 0;
    waiting.clear();
}

/**
 * Create a session
 */
std::shared_ptr<Session> SessionTable::create(std::string game_id, Cipher cipher, bool ordered, std::string_view ip, std::string_view counts_for)
{
    auto session = std::make_shared<Session>();

    session->id = random_bytes(kIdSize);
    session->key = random_bytes(kKeySize);
    session->cipher = cipher;
    session->counts_for = counts_for.empty() ? game_id : std::string(counts_for);
    session->game_id = std::move(game_id);
    session->ordered = ordered;
    session->address = ansekai::limits::source_of(ip);
    session->held = held_;

    std::scoped_lock lock(mutex_);

    auto count = [](const auto &counts, const std::string &name)
    {
        auto found = counts.find(name);

        return found == counts.end() ? 0 : found->second;
    };

    if (sessions_.size() >= kMaxSessions || count(of_game_, session->counts_for) >= kMaxSessionsOfGame || count(of_address_, session->address) >= kMaxSessionsOfAddress)
    {
        return nullptr;
    }

    of_game_[session->counts_for]++;
    of_address_[session->address]++;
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

    std::erase_if(sessions_, [this, &game_id](const auto &session)
    {
        if (session.second->game_id != game_id)
        {
            return false;
        }

        forget(*session.second);
        return true;
    });
}

/**
 * Remove the sessions that stayed quiet too long
 */
void SessionTable::expire()
{
    auto now = std::chrono::steady_clock::now();

    std::scoped_lock lock(mutex_);

    std::erase_if(sessions_, [this, now](const auto &session)
    {
        session.second->give_up_waiting(now);

        if (now - session.second->last_seen < (session.second->heard ? std::chrono::seconds(kIdleLimit) : kFirstPacket))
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
    for (auto [counts, name] : {std::pair(&of_game_, &session.counts_for), std::pair(&of_address_, &session.address)})
    {
        auto found = counts->find(*name);

        if (found != counts->end() && --found->second == 0)
        {
            counts->erase(found);
        }
    }
}
