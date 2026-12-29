#include "ansekai/jams/jams.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/jams/codes.hpp"
#include "ansekai/jams/gifts.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/rand.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <format>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::auth::Plan;
using ansekai::db::Database;
using ansekai::jams::Entry;
using ansekai::jams::Place;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kSigns = "ABCDEFGHJKMNPQRSTUVWXYZ23456789"; // None that look like another one
constexpr std::size_t kCodeSize = 12;
constexpr std::size_t kCodeGroup = 4;
constexpr std::size_t kMaxTyped = 40;
constexpr std::size_t kMaxSlug = 40;
constexpr std::chrono::seconds kLookEvery(60);

// What each game in the place of a jam that runs gets from it. The end stands there too, so also a jam that raises no limit is seen to end
#define ANSEKAI_JAM_LIMITS                                                                                                                                                           \
    "(SELECT m.game_id, jsonb_build_object('until', EXTRACT(EPOCH FROM j.ends_at)::bigint, 'loops', j.loops, 'loopTicks', j.loop_ticks, 'roomTicks', j.room_ticks, 'rooms', j.rooms) " \
    "AS limits FROM jam_members m JOIN jams j ON j.id = m.jam_id WHERE m.game_id IS NOT NULL AND m.removed_at IS NULL AND j.ends_at > now())"

namespace
{
    std::mutex wake_mutex;
    std::condition_variable_any wake;
    bool wanted = false;

    // A limit a jam adds, zero for what isn't a number
    int number_of(const json &limits, const char *name)
    {
        auto field = limits.find(name);

        return field != limits.end() && field->is_number_integer() ? static_cast<int>(std::clamp<int64_t>(field->get<int64_t>(), 0, 1000)) : 0;
    }

    // Mails before the end: thirty days for who was in it for longer than that, seven for who was in it for two weeks,
    // and one day for everybody else but those who came on the last one. The later one goes first: whoever is that near the end needs no other
    void tell_the_end(Database &database)
    {
        for (auto [days, member_for] : {std::pair(1, 1), std::pair(7, 14), std::pair(30, 45)})
        {
            auto rows = database.query("SELECT m.jam_id, m.user_id, j.name, to_char(j.ends_at AT TIME ZONE 'UTC', 'YYYY-MM-DD'), COALESCE(g.name, '') FROM jam_members m JOIN jams j ON j.id = m.jam_id "
                                       "LEFT JOIN games g ON g.id = m.game_id AND g.deleted_at IS NULL "
                                       "WHERE m.removed_at IS NULL AND (m.told = 0 OR (m.told > $1::int AND $1::int > 1)) AND j.ends_at > now() "
                                       "AND j.ends_at <= now() + $1::int * interval '1 day' AND j.ends_at - m.joined_at > $2::int * interval '1 day'",
                                       {std::to_string(days), std::to_string(member_for)});

            // Told and mailed one by one: a stop in between leaves the others for the next round
            for (const auto &row : rows)
            {
                database.query("UPDATE jam_members SET told = $3::int WHERE jam_id = $1 AND user_id = $2", {*row[0], *row[1], std::to_string(days)});
                ansekai::mail::send_to_user(database, *row[1], ansekai::mail::templates::kJamEnding, {{"jam", *row[2]}, {"date", *row[3]}, {"game", *row[4]}});
            }
        }
    }
} // namespace

/**
 * A plan with what the jam of a game adds
 */
Plan ansekai::jams::lifted(Plan plan, const std::string &extra)
{
    if (extra.size() <= 2)
    {
        return plan;
    }

    json limits = ansekai::core::parse_json(extra);
    auto until = limits.is_object() ? limits.find("until") : limits.end();
    auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

    // Read at each look: a node whose main is away takes the limits back by itself
    if (!limits.is_object() || until == limits.end() || !until->is_number_integer() || until->get<int64_t>() <= now)
    {
        return plan;
    }

    plan.max_loops = std::max(plan.max_loops, number_of(limits, "loops"));
    plan.max_tick_rate = std::max(plan.max_tick_rate, number_of(limits, "loopTicks"));
    plan.max_room_tick_rate = std::max(plan.max_room_tick_rate, number_of(limits, "roomTicks"));
    plan.max_rooms = std::max(plan.max_rooms, number_of(limits, "rooms"));

    return plan;
}

/**
 * What a game may do
 */
Plan ansekai::jams::plan_of(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT u.plan, g.extra_limits::text FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id});

    return lifted(ansekai::auth::plan_or_free(*rows.front()[0]), *rows.front()[1]);
}

/**
 * A new code
 */
std::string ansekai::jams::new_code()
{
    std::string code;

    // A byte above the last whole round of signs would make the first signs likelier
    while (code.size() < kCodeSize)
    {
        unsigned char byte = 0;

        if (RAND_bytes(&byte, 1) != 1)
        {
            throw std::runtime_error("no random bytes for a code");
        }

        if (byte < 256 / kSigns.size() * kSigns.size())
        {
            code.push_back(kSigns[byte % kSigns.size()]);
        }
    }

    return code;
}

/**
 * A code as people read it
 */
std::string ansekai::jams::written(const std::string &code)
{
    std::string text;

    for (std::size_t at = 0; at < code.size(); at += kCodeGroup)
    {
        text += (at == 0 ? "" : "-") + code.substr(at, kCodeGroup);
    }

    return text;
}

/**
 * A code as somebody typed it
 */
bool ansekai::jams::same_code(const std::string &code, const std::string &typed)
{
    std::string plain;

    for (char sign : typed.substr(0, kMaxTyped))
    {
        if (sign != '-' && sign != ' ')
        {
            plain.push_back(sign >= 'a' && sign <= 'z' ? static_cast<char>(sign - 32) : sign);
        }
    }

    return !code.empty() && plain.size() == code.size() && CRYPTO_memcmp(plain.data(), code.data(), code.size()) == 0;
}

/**
 * Can this be the name of a jam in a link
 */
bool ansekai::jams::valid_slug(const std::string &slug)
{
    auto letter = [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9'); };

    return slug.size() >= 2 && slug.size() <= kMaxSlug && letter(slug.front()) && letter(slug.back()) && std::ranges::all_of(slug, [&letter](char sign) { return letter(sign) || sign == '-'; });
}

/**
 * The page of a jam with its code
 */
std::string ansekai::jams::path_of(const std::string &slug, const std::string &code)
{
    bool clean = code.size() >= 4 && code.size() <= kMaxTyped &&
                 std::ranges::all_of(code, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= 'A' && sign <= 'Z') || (sign >= '0' && sign <= '9') || sign == '-'; });

    return valid_slug(slug) && clean ? "/jam/" + slug + "?code=" + code : "";
}

/**
 * Has a jam room for one more
 */
bool ansekai::jams::has_place(Database &database, const std::string &jam_id, const std::string &but)
{
    // A statement of its own: one that waited for the row of the jam would still count who was in it before the wait
    return *database.query("SELECT seats > (SELECT count(*) FROM jam_members WHERE jam_id = $1 AND removed_at IS NULL AND user_id IS DISTINCT FROM NULLIF($2, '')::uuid) FROM jams WHERE id = $1", {jam_id, but})
                .front()[0] == "t";
}

/**
 * The jam a code opens
 */
std::optional<std::string> ansekai::jams::opened_by(Database &database, const std::string &slug, const std::string &code)
{
    if (path_of(slug, code).empty())
    {
        return std::nullopt;
    }

    auto rows = database.query("SELECT id, code FROM jams WHERE slug = $1 AND open AND ends_at > now() FOR UPDATE", {slug});

    if (rows.empty() || !same_code(*rows.front()[1], code) || !has_place(database, *rows.front()[0]))
    {
        return std::nullopt;
    }

    return rows.front()[0];
}

/**
 * Give an account a place
 */
Entry ansekai::jams::enter(Database &database, const std::string &jam_id, const std::string &user_id)
{
    auto jam = database.query("SELECT open AND ends_at > now() FROM jams WHERE id = $1 FOR UPDATE", {jam_id});

    if (jam.empty())
    {
        return Entry::Closed;
    }

    // The same account from two places at once: the first one has the place by now, maybe the last there was
    if (auto member = database.query("SELECT removed_at IS NOT NULL FROM jam_members WHERE jam_id = $1 AND user_id = $2", {jam_id, user_id}); !member.empty())
    {
        return *member.front()[0] == "t" ? Entry::Removed : Entry::In;
    }

    if (*jam.front()[0] != "t")
    {
        return Entry::Closed;
    }

    if (!has_place(database, jam_id))
    {
        return Entry::Full;
    }

    database.query("INSERT INTO jam_members (jam_id, user_id, way) VALUES ($1, $2, 'code')", {jam_id, user_id});

    return Entry::In;
}

/**
 * The place of an account in a jam
 */
std::optional<Place> ansekai::jams::place_of(Database &database, const std::string &user_id, const std::string &slug)
{
    auto rows = database.query("SELECT m.jam_id, j.name, g.id, g.name FROM jam_members m JOIN jams j ON j.id = m.jam_id LEFT JOIN games g ON g.id = m.game_id AND g.deleted_at IS NULL "
                               "WHERE j.slug = $1 AND m.user_id = $2 AND m.removed_at IS NULL AND j.ends_at > now() FOR UPDATE OF m",
                               {valid_slug(slug) ? slug : "", user_id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    const auto &row = rows.front();

    return Place{*row[0], *row[1], row[2].value_or(""), row[3].value_or("")};
}

/**
 * Put a game into a place
 */
void ansekai::jams::put(Database &database, const std::string &user_id, const std::string &jam_id, const std::string &game_id)
{
    // Out of the one it has first, also of a jam that is over: a game is in one place at most
    database.query("UPDATE jam_members SET game_id = NULL WHERE game_id = $1", {game_id});

    if (!jam_id.empty())
    {
        database.query("UPDATE jam_members SET game_id = $3 WHERE jam_id = $1 AND user_id = $2", {jam_id, user_id, game_id});
    }
}

/**
 * Write what the jam of a game adds
 */
void ansekai::jams::write_limits(Database &database, const std::string &game_id)
{
    database.query("UPDATE games g SET extra_limits = COALESCE((SELECT w.limits FROM " ANSEKAI_JAM_LIMITS " w WHERE w.game_id = g.id), '{}') WHERE g.id = $1", {game_id});
}

/**
 * Give every game the limits of its jam
 */
void ansekai::jams::settle(Database &database, const std::string &user_id)
{
    auto differ = database.query("WITH differ AS (SELECT g.owner_id, string_agg(g.id::text, ',') AS games FROM (SELECT game_id AS id FROM jam_members WHERE game_id IS NOT NULL UNION SELECT id FROM games WHERE extra_limits <> '{}') x "
                                 "JOIN games g ON g.id = x.id LEFT JOIN " ANSEKAI_JAM_LIMITS " w ON w.game_id = g.id "
                                 "WHERE g.deleted_at IS NULL AND g.extra_limits IS DISTINCT FROM COALESCE(w.limits, '{}') AND ($1 = '' OR g.owner_id::text = $1) GROUP BY g.owner_id) "
                                 "SELECT owner_id, games FROM differ UNION ALL SELECT id, '' FROM users WHERE jams_unsettled AND ($1 = '' OR id::text = $1) AND id NOT IN (SELECT owner_id FROM differ)",
                                 {user_id});

    // One account after the other: a stop in the middle leaves the rest as they were, and the next round finds them. So it does with the one
    // it happened to, its mark goes only after everything that follows the new limits
    for (const auto &row : differ)
    {
        const std::string &owner = *row[0];

        try
        {
            std::string revision;

            {
                ansekai::db::Transaction transaction(database);

                // The place may have another game by now, so the limits are read once more with the account held
                database.query("SELECT 1 FROM users WHERE id = $1 FOR UPDATE", {owner});

                for (const auto &game : database.query("SELECT unnest(string_to_array($1, ','))", {*row[1]}))
                {
                    write_limits(database, *game[0]);
                }

                // A game that left its place counts for the plan again, one that took a place is let go
                ansekai::games::apply_game_limit(database, owner);
                revision = *database.query("UPDATE users SET account_revision = account_revision + 1, jams_unsettled = true WHERE id = $1 RETURNING account_revision", {owner}).front()[0];
                transaction.commit();
            }

            ansekai::games::stop_locked_games(database, owner);
            ansekai::loops::apply_plan(owner);
            ansekai::network::homes::push_user(database, owner);

            // Somebody else may have changed the account meanwhile and be in the middle of it, then the next round looks once more
            database.query("UPDATE users SET jams_unsettled = false WHERE id = $1 AND account_revision = $2::bigint", {owner, revision});
        }
        catch (const std::exception &error)
        {
            std::cerr << "the limits of a game in a game jam didn't change everywhere: " << error.what() << std::endl;
        }
    }
}

/**
 * End the limits that are over on a server whose main may be away
 */
void ansekai::jams::end_here(Database &database)
{
    for (const auto &row : database.query("SELECT DISTINCT owner_id FROM games WHERE extra_limits <> '{}' AND (extra_limits ->> 'until')::bigint <= EXTRACT(EPOCH FROM now())"))
    {
        // The plan alone counts for them already, the loops that run have to hear it. Only then the limits go, so a stop in between is no loss
        ansekai::loops::apply_plan(*row[0]);
        database.query("UPDATE games SET extra_limits = '{}' WHERE owner_id = $1 AND extra_limits <> '{}' AND (extra_limits ->> 'until')::bigint <= EXTRACT(EPOCH FROM now())", {*row[0]});
    }
}

/**
 * Settle everybody soon, without the one who asks waiting for it
 */
void ansekai::jams::settle_soon()
{
    {
        std::scoped_lock lock(wake_mutex);

        wanted = true;
    }

    wake.notify_all();
}

/**
 * End what is over, tell its people before and work off the gifts
 */
void ansekai::jams::run(std::stop_token stop)
{
    std::unique_lock lock(wake_mutex);

    while (!stop.stop_requested())
    {
        bool more = false; // Gifts go out a page of people at a time, what else there is to do here has its turn in between

        wanted = false;
        lock.unlock();

        try
        {
            auto &database = ansekai::db::thread_connection();

            if (ansekai::site::settings()->role == "main")
            {
                settle(database);
                tell_the_end(database);
                more = gifts::work(database, stop);
            }
            else
            {
                end_here(database);
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "looking after the game jams failed: " << error.what() << std::endl;
        }

        lock.lock();
        wake.wait_for(lock, stop, kLookEvery, [more] { return wanted || more; });
    }
}
