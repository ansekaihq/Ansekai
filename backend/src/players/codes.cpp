#include "ansekai/players/codes.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/sender.hpp"
#include "ansekai/site/secrets.hpp"

#include <cctype>
#include <cstdint>
#include <format>
#include <vector>

/**
 * Usings
 */
using ansekai::auth::hash_password;
using ansekai::auth::random_token;
using ansekai::auth::same_text;
using ansekai::auth::sha256_hex;
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::players::Player;
using ansekai::players::codes::Answer;
using ansekai::players::codes::Confirmed;
using ansekai::players::codes::Done;
using ansekai::players::codes::Wish;

/**
 * Constants
 */
constexpr std::string_view kLetters = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"; // 32, without the ones that look alike
constexpr int kCodeLetters = 8;
constexpr int kTicketBytes = 32;
constexpr int kMaxTries = 5;
constexpr int kLife = 60;       // Minutes of a ticket and of its code, the same for everybody and every mail. The mail says thirty, the rest is for its way
constexpr int kMailsAtOnce = 3; // Of one purpose in ten minutes, to one player
constexpr int kMailsADay = 10;  // Then one an hour
constexpr int kMaxTickets = 1000; // Of one address and purpose, the oldest without a mail go first

namespace
{
    // People paste "K7QM 4TXP", write small letters or put a space after the code
    std::string letters_of(std::string_view code)
    {
        std::string letters;

        for (char letter : code.substr(0, 64))
        {
            char large = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));

            if (kLetters.contains(large))
            {
                letters += large;
            }
        }

        return letters;
    }

    // May this player get another mail of this kind now
    bool room_for(Database &database, const Wish &wish)
    {
        auto counts = database.query("SELECT count(*) FILTER (WHERE created_at > now() - interval '10 minutes'), count(*), COALESCE(max(created_at) < now() - interval '1 hour', true) "
                                     "FROM player_codes WHERE player_id = $1 AND purpose = $2 AND mailed AND created_at > now() - interval '1 day'",
                                     {wish.player->id, wish.purpose});
        const auto &row = counts.front();
        int today = std::stoi(*row[1]);

        // An address nobody proved may be the mailbox of a stranger, and whoever makes many accounts could send each of them there. So all mails of the game to
        // it count together, whatever they are for and whoever asked
        if (!wish.player->verified || wish.purpose == ansekai::players::codes::kChange)
        {
            auto all = database.query("SELECT count(*), COALESCE(max(created_at) < now() - interval '1 hour', true) FROM player_codes WHERE game_id = $1 AND address = $2 AND mailed "
                                      "AND created_at > now() - interval '1 day'",
                                      {wish.game_id, wish.address});

            // One an hour is always left for a new password: no stranger may use up what the owner of the mailbox needs to get in
            if (std::stoi(*all.front()[0]) >= kMailsADay)
            {
                return wish.purpose == ansekai::players::codes::kReset && *all.front()[1] == "t";
            }
        }

        if (today >= kMailsADay)
        {
            return *row[2] == "t"; // One an hour, the code of the one before lives until then
        }

        return std::stoi(*row[0]) < kMailsAtOnce;
    }

    // One try of a ticket, taken before anything is compared: guesses sent at once each take one, the sixth finds none left
    ansekai::db::Rows take_try(Database &database, const std::string &game_id, const std::string &ticket, const char *purposes)
    {
        return database.query(std::format("UPDATE player_codes c SET tries = tries + 1 WHERE c.ticket_hash = $1 AND c.game_id = $2 AND c.purpose IN ({}) AND c.expires_at > now() AND c.tries < {} "
                                          "AND (c.player_id IS NULL OR c.access_epoch = (SELECT p.access_epoch FROM players p WHERE p.id = c.player_id)) "
                                          "RETURNING COALESCE(c.player_id::text, ''), c.purpose, c.address, COALESCE(c.from_address, ''), c.both_codes, c.access_epoch",
                                          purposes, kMaxTries),
                              {sha256_hex(ticket), game_id});
    }

    enum class Match
    {
        None,
        Right,
        Ours // It came with a mail of ours, no developer could read it on the way
    };

    // Any code of a mail that is still good is the right one, whichever of them the player opened
    Match right_code(Database &database, const std::string &player_id, const std::string &purpose, const std::string &address, std::string_view what, const std::string &to,
                    const std::string &typed)
    {
        Match match = Match::None;
        std::string letters = letters_of(typed);

        for (const auto &row : database.query("SELECT ticket_hash, ours FROM player_codes WHERE player_id = $1 AND purpose = $2 AND address = $3 AND mailed AND expires_at > now() "
                                              "ORDER BY created_at DESC LIMIT 20",
                                              {player_id, purpose, address}))
        {
            std::string code = ansekai::players::codes::code_of(what, *row[0], to);

            if (!code.empty() && same_text(code, letters))
            {
                match = *row[1] == "t" ? Match::Ours : match == Match::Ours ? match : Match::Right;
            }
        }

        return match;
    }
} // namespace

/**
 * The letters of a code
 */
std::string ansekai::players::codes::code_of(std::string_view purpose, std::string_view ticket_hash, std::string_view address)
{
    std::string key = ansekai::site::secrets::derived("player codes");

    if (key.empty())
    {
        return "";
    }

    // Forty of its bits: whoever guesses has five tries a ticket and never learns how close it was
    std::string text = std::string(purpose) + "\n" + std::string(ticket_hash) + "\n" + std::string(address);
    std::uint64_t value = std::stoull(ansekai::auth::hmac_sha256_hex(key, text).substr(0, kCodeLetters * 5 / 4), nullptr, 16);
    std::string code;

    for (int index = 0; index < kCodeLetters; index++, value >>= 5)
    {
        code += kLetters[value & 31];
    }

    return code;
}

/**
 * Is another proof of the address worth something
 */
bool ansekai::players::codes::again(Database &database, const Player &player)
{
    auto account = ansekai::game_mail::code_account(database, player.game_id);

    return account && account->ready && !sure_of(database, player.id);
}

/**
 * A ticket for a code
 */
std::string ansekai::players::codes::ask(Database &database, const Wish &wish)
{
    auto account = ansekai::game_mail::code_account(database, wish.game_id);

    if (!account)
    {
        return "";
    }

    std::string ticket = random_token(kTicketBytes);
    std::string hash = sha256_hex(ticket);
    bool change = wish.purpose == kChange;

    Transaction transaction(database);

    // One player at a time: requests that come together count each other
    database.query("SELECT pg_advisory_xact_lock(hashtextextended($1, 0))", {"player codes " + wish.game_id + wish.purpose + (wish.player ? wish.player->id : wish.address)});
    database.query("DELETE FROM player_codes WHERE ticket_hash IN (SELECT ticket_hash FROM player_codes WHERE game_id = $1 AND purpose = $2 AND address = $3 AND NOT mailed "
                   "ORDER BY created_at DESC OFFSET $4::int)",
                   {wish.game_id, wish.purpose, wish.address, std::to_string(kMaxTickets)});

    // An address that is none for a mail gets none and says nothing about it, a player may have registered with one long ago
    bool mail = wish.player && ansekai::game_mail::strict_address(wish.address) && room_for(database, wish);

    // For a mail of ours only a proof counts that no developer could make alone
    bool proven = wish.player && wish.player->verified && (!account->ready || sure_of(database, wish.player->id));

    database.query("INSERT INTO player_codes (ticket_hash, game_id, player_id, purpose, address, from_address, both_codes, access_epoch, mailed, ours, expires_at) "
                   "VALUES ($1, $2, NULLIF($3, '')::uuid, $4, $5, NULLIF($6, ''), $7, $8::bigint, $9, $10, now() + $11::int * interval '1 minute')",
                   {hash, wish.game_id, wish.player ? wish.player->id : "", wish.purpose, wish.address, change ? wish.player->email : "",
                    change && wish.player->verified ? "t" : "f", wish.player ? std::to_string(wish.player->access_epoch) : "0", mail ? "t" : "f", mail && account->ready ? "t" : "f", std::to_string(kLife)});

    if (mail)
    {
        // The last part of the day of the provider is for players who proved their address: nobody else can use it up
        ansekai::game_mail::add_code(database, account->id, wish.game_id, wish.player->id, wish.purpose, hash, wish.locale, proven && !change, kLife);

        if (change && wish.player->verified && ansekai::game_mail::strict_address(wish.player->email))
        {
            ansekai::game_mail::add_code(database, account->id, wish.game_id, wish.player->id, "move", hash, wish.locale, proven, kLife);
        }
    }

    transaction.commit();

    if (mail)
    {
        ansekai::game_mail::wake();
    }

    return ticket;
}

/**
 * Set a new password with a code
 */
Done ansekai::players::codes::reset(Database &database, const std::string &game_id, const std::string &ticket, const std::string &code, const std::string &password)
{
    auto rows = take_try(database, game_id, ticket, "'reset'");

    if (rows.empty())
    {
        return {};
    }

    const std::string player_id = *rows.front()[0];
    const std::string address = *rows.front()[2];

    Match match = player_id.empty() ? Match::None : right_code(database, player_id, kReset, address, kReset, address, code);

    if (match == Match::None)
    {
        return {.answer = Answer::Wrong, .player_id = ""};
    }

    // Outside of any transaction: it waits for its place among the hashes, and a server that has none now leaves the ticket as good as before
    std::string hash = hash_password(password, game_id);

    Transaction transaction(database);

    // The one that takes the ticket is the one that sets the password, two requests can't both be it
    auto taken = database.query("UPDATE player_codes SET expires_at = created_at WHERE ticket_hash = $1 AND expires_at > now() RETURNING access_epoch", {sha256_hex(ticket)});

    if (taken.empty())
    {
        return {};
    }

    // Whoever reads the mail has the address. A Google account that was linked before anybody proved it may be of somebody else, it opens nothing any more
    auto changed = database.query("UPDATE players p SET password_hash = $2, email_verified_at = COALESCE(p.email_verified_at, now()), "
                                  "email_sure_at = CASE WHEN $5::boolean THEN COALESCE(p.email_sure_at, now()) ELSE p.email_sure_at END, google_id = CASE WHEN b.first THEN NULL ELSE p.google_id END "
                                  "FROM (SELECT id, email_verified_at IS NULL AS first FROM players WHERE id = $1 FOR UPDATE) b WHERE p.id = b.id AND p.email = $3 AND p.access_epoch = $4::bigint "
                                  "RETURNING b.first",
                                  {player_id, hash, address, *taken.front()[0], match == Match::Ours ? "t" : "f"});

    if (changed.empty())
    {
        return {};
    }

    close_access(database, player_id);
    transaction.commit();

    return {.answer = Answer::Done, .player_id = player_id, .verified = *changed.front()[0] == "t"};
}

/**
 * Prove an address or move to another one
 */
Confirmed ansekai::players::codes::confirm(Database &database, const Player &player, std::string_view token, const std::string &ticket, const std::string &code,
                                           const std::string &current_code)
{
    auto rows = take_try(database, player.game_id, ticket, "'verify', 'change'");

    // The ticket of somebody else is no ticket
    if (rows.empty() || *rows.front()[0] != player.id)
    {
        return {};
    }

    const std::string purpose = *rows.front()[1];
    const std::string address = *rows.front()[2];
    const std::string from = *rows.front()[3];
    bool both = *rows.front()[4] == "t";

    Match match = right_code(database, player.id, purpose, address, purpose, address, code);
    bool agreed = !both || right_code(database, player.id, purpose, address, "move", from, current_code) != Match::None;

    if (match == Match::None || !agreed)
    {
        return {.answer = Answer::Wrong, .player = {}};
    }

    try
    {
        Transaction transaction(database);

        if (database.query("UPDATE player_codes SET expires_at = created_at WHERE ticket_hash = $1 AND expires_at > now() RETURNING 1", {sha256_hex(ticket)}).empty())
        {
            return {};
        }

        Player now = player;
        auto changed = purpose == kVerify
                           ? database.query("UPDATE players p SET email_verified_at = COALESCE(p.email_verified_at, now()), email_sure_at = CASE WHEN $4::boolean THEN COALESCE(p.email_sure_at, now()) "
                                            "ELSE p.email_sure_at END FROM (SELECT id, email_verified_at IS NULL AS first FROM players "
                                            "WHERE id = $1 FOR UPDATE) b WHERE p.id = b.id AND p.email = $2 AND p.access_epoch = $3::bigint RETURNING b.first",
                                            {player.id, address, *rows.front()[5], match == Match::Ours ? "t" : "f"})
                           // An address that was proven since this was asked for agrees too, or it goes nowhere
                           : database.query("UPDATE players p SET email = $2, email_verified_at = now(), email_sure_at = CASE WHEN $6::boolean THEN now() END, google_id = CASE WHEN b.first AND p.password_hash <> '' THEN NULL ELSE p.google_id END "
                                            "FROM (SELECT id, email_verified_at IS NULL AS first FROM players WHERE id = $1 FOR UPDATE) b "
                                            "WHERE p.id = b.id AND p.email = $4 AND p.access_epoch = $3::bigint AND (b.first OR $5::boolean) RETURNING b.first",
                                            {player.id, address, *rows.front()[5], from, both ? "t" : "f", match == Match::Ours ? "t" : "f"});

        if (changed.empty())
        {
            return {};
        }

        if (purpose == kVerify)
        {
            database.query("UPDATE player_codes SET expires_at = created_at WHERE player_id = $1 AND purpose = 'verify' AND expires_at > created_at", {player.id});
        }
        else
        {
            // The one that moved stays signed in, everyone else has to sign in with the new address
            close_access(database, player.id, token);
        }

        transaction.commit();
        now.email = address;
        now.verified = true;

        return {.answer = Answer::Done, .player = now, .verified = *changed.front()[0] == "t"};
    }
    catch (const ansekai::db::DatabaseError &error)
    {
        if (error.unique_violation())
        {
            return {.answer = Answer::Taken, .player = {}};
        }

        throw;
    }
}
