#include "ansekai/link/sessions.hpp"

#include "ansekai/limits/limits.hpp"

#include <openssl/rand.h>

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

/**
 * Usings
 */
using ansekai::link::Session;
using ansekai::link::SessionTable;
using ansekai::link::Transport;
using ansekai::link::Turn;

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
constexpr std::size_t kMaxWaiting = 256;         // Messages that wait for their turn at once
constexpr std::size_t kMaxWaitingBytes = 64 * 1024;
constexpr std::size_t kMaxRows = 64;
constexpr uint32_t kMaxAhead = 32;    // Of a module over UDP, where all wait for a lost one: the places are for the next ones
constexpr std::size_t kMaxMissed = 256;
constexpr std::chrono::milliseconds kMayCome(350); // A client sends a call again after 250 ms, what didn't come until then was sent once
constexpr std::size_t kMaxResponses = 64;
constexpr std::size_t kMaxFresh = 320;            // While they are new: more than can wait, a client may ask for each of them again
constexpr std::chrono::seconds kFreshAnswer(12); // A client gives up after 10 s
constexpr std::size_t kMaxResponseBytes = 128 * 1024;
constexpr std::size_t kEntry = 96;                  // What a message that waits takes besides its text, about
constexpr std::size_t kMaxHeld = 256 * 1024 * 1024; // Of all sessions together, above it nothing more waits
constexpr std::chrono::seconds kWaitForTurn(10);    // A client that is there says something long before this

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
 * Is this a message that didn't come before
 */
bool Session::is_new(uint32_t id) const
{
    if (id < next_id)
    {
        auto range = missed.upper_bound(id);

        return range != missed.begin() && std::prev(range)->second >= id;
    }

    auto row = ahead.upper_bound(id);

    return row == ahead.begin() || std::prev(row)->second.last < id;
}

/**
 * A message came
 */
void Session::came(uint32_t id, std::chrono::steady_clock::time_point now)
{
    if (id < next_id)
    {
        auto range = missed.upper_bound(id);

        if (range == missed.begin() || std::prev(range)->second < id)
        {
            return;
        }

        // What is left of the range stands before and behind it
        auto [first, last] = *--range;

        missed.erase(range);

        if (first < id)
        {
            missed.emplace(first, id - 1);
        }

        if (id < last)
        {
            missed.emplace(id + 1, last);
        }

        forget_missed();
        return;
    }

    if (id == next_id)
    {
        next_id++;
    }
    else
    {
        // It goes to the row it stands behind or before, and may close the gap between two
        auto after = ahead.upper_bound(id);
        auto before = after == ahead.begin() ? ahead.end() : std::prev(after);
        bool joins = before != ahead.end() && before->second.last + 1 == id;

        if (joins)
        {
            before->second.last = id;
        }
        else
        {
            // In a gap that is known already the ones before it are missing as long as that is
            before = ahead.emplace_hint(after, id, Row{id, after == ahead.end() ? now : after->second.since});
        }

        if (after != ahead.end() && after->first == id + 1)
        {
            before->second.last = after->second.last;
            before->second.since = joins ? before->second.since : after->second.since;
            ahead.erase(after);
        }
    }

    // The gap before the first row closed
    if (!ahead.empty() && ahead.begin()->first == next_id)
    {
        next_id = ahead.begin()->second.last + 1;
        ahead.erase(ahead.begin());
    }

    // Over UDP each row of a module has a message that waits, so there are never many
    if ((once || via == Transport::Tcp) && ahead.size() > kMaxRows)
    {
        skip();
    }
}

/**
 * Keep a message until its turn
 */
bool Session::wait(uint32_t id, std::string text, Turn turn)
{
    std::size_t size = text.size() + kEntry;
    bool full = waiting.size() >= kMaxWaiting || waiting_bytes + size > kMaxWaitingBytes;

    // Over UDP what finds no room comes again
    if (!once && via == Transport::Udp)
    {
        full = full || waiting.size() >= kMaxAhead || (id > next_id && id - next_id > kMaxAhead);
    }

    // The missing one that all others wait for finds room, without it none of them would ever go. When it is here no other one is that
    bool first = id <= next_id && (waiting.empty() || waiting.begin()->first > next_id);

    // The memory of all sessions may be full because of others, one message of each waits all the same: without it no lost one would ever be given up
    bool alone = first || waiting.empty();

    if ((full && !first) || (*held + size > kMaxHeld && !alone))
    {
        return false;
    }

    if (waiting.try_emplace(id, Waiting{std::move(text), turn}).second)
    {
        waiting_bytes += size;
        *held += size;
    }

    return true;
}

/**
 * The message whose turn it is
 */
std::optional<uint32_t> Session::turn(std::chrono::steady_clock::time_point now)
{
    bool lossless = via == Transport::Tcp;

    // What is missing that long was sent once, or it is a call that got lost twice: that one runs when it comes
    while ((once || lossless) && !ahead.empty() && (lossless || now - ahead.begin()->second.since >= kMayCome))
    {
        skip();
    }

    if (waiting.empty())
    {
        return std::nullopt;
    }

    const auto &[id, message] = *waiting.begin();

    // One that is missing before it may still come
    return message.turn == Turn::Ordered && next_id < id ? std::nullopt : std::optional(id);
}

/**
 * When a message goes on without the one before it
 */
std::optional<std::chrono::steady_clock::time_point> Session::goes_on() const
{
    return once && !waiting.empty() && !ahead.empty() ? std::optional(ahead.begin()->second.since + kMayCome) : std::nullopt;
}

/**
 * Let go of a message that waited
 */
std::string Session::take(uint32_t id)
{
    auto found = waiting.find(id);

    if (found == waiting.end())
    {
        return "";
    }

    std::string text = std::move(found->second.text);

    waiting.erase(found);
    waiting_bytes -= text.size() + kEntry;
    *held -= text.size() + kEntry;

    return text;
}

/**
 * Nobody waits any more for the messages before the first row
 */
void Session::skip()
{
    auto row = ahead.begin();

    missed.emplace(next_id, row->first - 1);
    forget_missed();

    next_id = row->second.last + 1;
    ahead.erase(row);
}

/**
 * The oldest ranges go, the client gave up on them long ago
 */
void Session::forget_missed()
{
    while (missed.size() > kMaxMissed)
    {
        missed.erase(missed.begin());
    }
}

/**
 * Let go of all that wait
 */
void Session::drop_waiting()
{
    if (waiting.empty())
    {
        return;
    }

    if (!once && via == Transport::Udp && missed.empty())
    {
        // None of a module from here on ran, all of them are new when they come again
        next_id = std::min(next_id, waiting.begin()->first);
        ahead.clear();
    }
    else
    {
        while (!ahead.empty())
        {
            skip();
        }

        // An input or a note is sent once, only a call comes again
        for (const auto &[id, message] : waiting)
        {
            if (message.turn == Turn::Ordered)
            {
                missed.emplace(id, id);
            }
        }

        forget_missed();
    }

    *held -= waiting_bytes;
    waiting_bytes = 0;
    waiting.clear();
}

/**
 * Keep an answer
 */
void Session::keep_answer(uint32_t id, std::string answer, std::chrono::steady_clock::time_point now)
{
    auto [kept, added] = responses.try_emplace(id);

    response_bytes += answer.size() - kept->second.text.size();
    *held += answer.size() - kept->second.text.size();
    kept->second = {std::move(answer), now};

    // This one stays whatever its size, the client may not have it yet; without an order it can be older than the others
    while (responses.size() > 1)
    {
        auto oldest = responses.begin()->first == id ? std::next(responses.begin()) : responses.begin();
        std::size_t most = now - oldest->second.since < kFreshAnswer ? kMaxFresh : kMaxResponses;

        if (responses.size() <= most && response_bytes <= kMaxResponseBytes && *held <= kMaxHeld)
        {
            break;
        }

        response_bytes -= oldest->second.text.size();
        *held -= oldest->second.text.size();
        responses.erase(oldest);
    }
}

/**
 * Let go what waits for a client that says nothing any more
 */
void Session::give_up_waiting(std::chrono::steady_clock::time_point now)
{
    if (running.empty() && now - last_seen >= kWaitForTurn)
    {
        drop_waiting();
    }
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
