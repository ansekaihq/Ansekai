#include "ansekai/auth/codes.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/mail/mail.hpp"

#include <cctype>
#include <cstdint>
#include <format>
#include <iostream>
#include <string>
#include <string_view>

/**
 * Usings
 */
using ansekai::auth::CodeCheck;
using ansekai::auth::CodeResult;
using ansekai::auth::CodeTicket;
using Database = ansekai::db::Database;

/**
 * Constants
 */
constexpr std::size_t kTicketSize = 32;
constexpr int kLifeMinutes = 10;
constexpr int kMaxTries = 5;         // Wrong codes a ticket takes before it is gone
constexpr int kMaxCodes = 5;         // Mails of one purpose an email gets while a code lives, more would fill an inbox
constexpr int kMaxTickets = 1000;    // Tickets of one purpose an email has at once, the oldest without a mail go first
constexpr std::string_view kLetters = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"; // 32, without the ones that look alike
constexpr int kCodeLetters = 8;

namespace
{
    // The code is bound to its email and its purpose, the same letters for another one are another hash
    std::string code_hash(const std::string &purpose, const std::string &email, const std::string &code)
    {
        return ansekai::auth::sha256_hex(purpose + ":" + email + ":" + code);
    }

    // Each purpose counts its own, and only for as long as a code lives: an email that got enough mails still has a code that works in the newest one
    bool room_for_mail(Database &database, const char *purpose, const std::string &email)
    {
        database.query("DELETE FROM email_codes WHERE expires_at < now()");
        database.query("DELETE FROM email_codes WHERE ticket_hash IN (SELECT ticket_hash FROM email_codes WHERE email = $1 AND purpose = $2 AND NOT mailed "
                       "ORDER BY created_at DESC OFFSET $3)",
                       {email, purpose, std::to_string(kMaxTickets)});

        auto lately = database.query("SELECT count(*) FROM email_codes WHERE email = $1 AND purpose = $2 AND mailed", {email, purpose});

        return std::stoi(*lately.front()[0]) < kMaxCodes;
    }

    const char *template_of(const std::string &purpose)
    {
        if (purpose == ansekai::auth::codes::kSignUp)
        {
            return ansekai::mail::templates::kSignUpCode;
        }

        if (purpose == ansekai::auth::codes::kEmail)
        {
            return ansekai::mail::templates::kEmailCode;
        }

        return purpose == ansekai::auth::codes::kReset ? ansekai::mail::templates::kResetCode : ansekai::mail::templates::kSignInCode;
    }
} // namespace

/**
 * Make a code
 */
std::string ansekai::auth::new_code()
{
    // 40 random bits: however many tickets someone asks for, guessing gets nowhere
    std::uint64_t value = std::stoull(random_token(kCodeLetters * 5 / 8), nullptr, 16);
    std::string code;

    for (int index = 0; index < kCodeLetters; index++, value >>= 5)
    {
        code += kLetters[value & 31];
    }

    return code;
}

/**
 * The letters of a typed code
 */
std::string ansekai::auth::letters_of(const std::string &code)
{
    std::string letters;

    // People paste "K7QM 4TXP", write small letters or put a space after the code
    for (char letter : code)
    {
        char large = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));

        if (kLetters.contains(large))
        {
            letters += large;
        }
    }

    return letters;
}

/**
 * A code as a mail shows it
 */
std::string ansekai::auth::shown_code(const std::string &code)
{
    return code.substr(0, kCodeLetters / 2) + " " + code.substr(kCodeLetters / 2);
}

/**
 * Mail a new code
 */
std::string ansekai::auth::send_code(Database &database, const char *purpose, const CodeTicket &ticket)
{
    // Asking again and again, or a stranger who does, never closes the way of the owner: without room for another mail the ticket opens with the code
    // of the newest one in the inbox
    bool mailed = room_for_mail(database, purpose, ticket.email);
    std::string token = random_token(kTicketSize);
    std::string code = new_code();

    database.query(std::format("INSERT INTO email_codes (ticket_hash, purpose, email, user_id, display_name, password_hash, code_hash, mailed, access_epoch, came_from, expires_at) "
                               "VALUES ($1, $2, $3, NULLIF($4, '')::uuid, $5, NULLIF($6, ''), $7, $8, $9, NULLIF($10, ''), now() + interval '{} minutes')",
                               kLifeMinutes),
                   {sha256_hex(token), purpose, ticket.email, ticket.user_id, ticket.display_name, ticket.password_hash, mailed ? code_hash(purpose, ticket.email, code) : "",
                    mailed ? "true" : "false", std::to_string(ticket.access_epoch), ticket.came_from});

    if (!mailed)
    {
        return token;
    }

    // Without a mail server the one who runs it reads the code in the log, nobody else can sign in then
    if (!ansekai::mail::enabled())
    {
        std::cerr << "mail off, the " << purpose << " code of " << ticket.email << " is " << code << std::endl;
    }

    ansekai::mail::send(database, ticket.email, template_of(purpose),
                        {{"name", ticket.display_name}, {"code", shown_code(code)}, {"minutes", kLifeMinutes}});

    return token;
}

/**
 * Tell an email that it has an account, where a code would have gone
 */
std::string ansekai::auth::send_taken(Database &database, const char *purpose, const std::string &email)
{
    bool mailed = room_for_mail(database, purpose, email);

    // The row counts toward the mails of the email, its hash is of no code
    std::string token = random_token(kTicketSize);

    database.query(std::format("INSERT INTO email_codes (ticket_hash, purpose, email, code_hash, mailed, expires_at) VALUES ($1, $2, $3, $4, $5, now() + interval '{} minutes')",
                               kLifeMinutes),
                   {sha256_hex(token), purpose, email, random_token(kTicketSize), mailed ? "true" : "false"});

    if (mailed)
    {
        ansekai::mail::send(database, email, ansekai::mail::templates::kAccountExists, {{"purpose", purpose}});
    }

    return token;
}

/**
 * Check a code
 */
CodeResult ansekai::auth::check_code(Database &database, const char *purpose, const std::string &ticket, const std::string &code)
{
    if (ticket.empty())
    {
        return {};
    }

    // A guess takes its try before it is compared, in one statement: guesses sent at once each take one, the sixth finds none left.
    // A ticket of an account whose password or email changed since is gone, however it came to be here
    std::string ticket_hash = sha256_hex(ticket);
    auto rows = database.query("UPDATE email_codes SET attempts = attempts + 1 WHERE ticket_hash = $1 AND purpose = $2 AND expires_at > now() AND attempts < $3 "
                               "AND (user_id IS NULL OR access_epoch = (SELECT u.access_epoch FROM users u WHERE u.id = user_id)) RETURNING email",
                               {ticket_hash, purpose, std::to_string(kMaxTries)});

    if (rows.empty())
    {
        return {};
    }

    // Any code that waits in the inbox for this purpose is the right one, whichever of the mails the person opened
    std::string email = *rows.front()[0];
    std::string typed = code_hash(purpose, email, letters_of(code));
    bool right = false;

    for (const auto &waiting : database.query("SELECT code_hash FROM email_codes WHERE email = $1 AND purpose = $2 AND mailed AND expires_at > now()", {email, purpose}))
    {
        right = same_text(*waiting[0], typed) || right;
    }

    if (!right)
    {
        return {.check = CodeCheck::Wrong, .ticket = {}};
    }

    // Taking the row is what uses the ticket, two requests with it can't both get it. The code itself opens nothing after that either
    auto taken = database.query("DELETE FROM email_codes WHERE ticket_hash = $1 "
                                "RETURNING email, COALESCE(user_id::text, ''), COALESCE(display_name, ''), COALESCE(password_hash, ''), access_epoch, COALESCE(came_from, '')",
                                {ticket_hash});

    database.query("UPDATE email_codes SET code_hash = '' WHERE email = $1 AND purpose = $2 AND code_hash = $3", {email, purpose, typed});

    if (taken.empty())
    {
        return {};
    }

    const auto &row = taken.front();

    return {.check = CodeCheck::Done, .ticket = {*row[0], *row[1], *row[2], *row[3], std::stoi(*row[4]), *row[5]}};
}

/**
 * Send nothing to an email without an account
 */
std::string ansekai::auth::send_nothing(Database &database, const char *purpose, const std::string &email)
{
    std::string token = random_token(kTicketSize);

    // The same row and the same work as for an email that gets a code, so neither the time of the answer nor what a wrong code gets later tells them apart
    static_cast<void>(room_for_mail(database, purpose, email));
    database.query(std::format("INSERT INTO email_codes (ticket_hash, purpose, email, code_hash, mailed, expires_at) VALUES ($1, $2, $3, '', false, now() + interval '{} minutes')", kLifeMinutes),
                   {sha256_hex(token), purpose, email});

    return token;
}
