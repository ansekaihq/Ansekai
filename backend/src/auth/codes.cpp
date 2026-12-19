#include "ansekai/auth/codes.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/mail/mail.hpp"

#include <cstdint>
#include <format>
#include <iostream>
#include <string>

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
constexpr int kMaxCodes = 5;         // Codes of one purpose an email gets in a window, more would fill an inbox and give more guesses
constexpr int kWindowMinutes = 15;

namespace
{
    // Six digits, the remainder of 32 random bits leans on no number enough to matter
    std::string new_code()
    {
        std::uint32_t value = static_cast<std::uint32_t>(std::stoul(ansekai::auth::random_token(4), nullptr, 16));

        return std::format("{:06}", value % 1000000);
    }

    // The code is bound to its ticket, the same six digits of another ticket are another hash
    std::string code_hash(const std::string &ticket, const std::string &code)
    {
        return ansekai::auth::sha256_hex(ticket + ":" + code);
    }

    // People paste "123 456" or put a space after the code
    std::string digits_of(const std::string &code)
    {
        std::string digits;

        for (char letter : code)
        {
            if (letter >= '0' && letter <= '9')
            {
                digits += letter;
            }
        }

        return digits;
    }

    // Each purpose counts its own: anyone can ask for a reset of any address, its codes must not use up the sign in of the owner
    bool room_for_code(Database &database, const char *purpose, const std::string &email)
    {
        database.query("DELETE FROM email_codes WHERE created_at < now() - interval '1 day'");

        auto lately = database.query(std::format("SELECT count(*) FROM email_codes WHERE email = $1 AND purpose = $2 AND created_at > now() - interval '{} minutes'", kWindowMinutes),
                                     {email, purpose});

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
 * Mail a new code
 */
std::optional<std::string> ansekai::auth::send_code(Database &database, const char *purpose, const CodeTicket &ticket)
{
    if (!room_for_code(database, purpose, ticket.email))
    {
        return std::nullopt;
    }

    std::string token = random_token(kTicketSize);
    std::string code = new_code();

    database.query(std::format("INSERT INTO email_codes (ticket_hash, purpose, email, user_id, display_name, password_hash, code_hash, expires_at) "
                               "VALUES ($1, $2, $3, NULLIF($4, '')::uuid, $5, NULLIF($6, ''), $7, now() + interval '{} minutes')",
                               kLifeMinutes),
                   {sha256_hex(token), purpose, ticket.email, ticket.user_id, ticket.display_name, ticket.password_hash, code_hash(token, code)});

    // Without a mail server the one who runs it reads the code in the log, nobody else can sign in then
    if (!ansekai::mail::enabled())
    {
        std::cerr << "mail off, the " << purpose << " code of " << ticket.email << " is " << code << std::endl;
    }

    ansekai::mail::send(database, ticket.email, template_of(purpose),
                        {{"name", ticket.display_name}, {"code", code.substr(0, 3) + " " + code.substr(3)}, {"minutes", kLifeMinutes}});

    return token;
}

/**
 * Tell an email that it has an account, where a code would have gone
 */
std::optional<std::string> ansekai::auth::send_taken(Database &database, const char *purpose, const std::string &email)
{
    if (!room_for_code(database, purpose, email))
    {
        return std::nullopt;
    }

    // The row counts toward the codes of the email, its hash is of no code
    std::string token = random_token(kTicketSize);

    database.query(std::format("INSERT INTO email_codes (ticket_hash, purpose, email, code_hash, expires_at) VALUES ($1, $2, $3, $4, now() + interval '{} minutes')", kLifeMinutes),
                   {sha256_hex(token), purpose, email, random_token(kTicketSize)});

    ansekai::mail::send(database, email, ansekai::mail::templates::kAccountExists, {{"purpose", purpose}});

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

    // A guess takes its try before it is compared, in one statement: guesses sent at once each take one, the sixth finds none left
    std::string ticket_hash = sha256_hex(ticket);
    auto rows = database.query("UPDATE email_codes SET attempts = attempts + 1 WHERE ticket_hash = $1 AND purpose = $2 AND expires_at > now() AND attempts < $3 "
                               "RETURNING code_hash",
                               {ticket_hash, purpose, std::to_string(kMaxTries)});

    if (rows.empty())
    {
        return {};
    }

    if (!same_text(*rows.front()[0], code_hash(ticket, digits_of(code))))
    {
        return {.check = CodeCheck::Wrong, .ticket = {}};
    }

    // Taking the row is what uses the code, two requests with it can't both get it
    auto taken = database.query("DELETE FROM email_codes WHERE ticket_hash = $1 "
                                "RETURNING email, COALESCE(user_id::text, ''), COALESCE(display_name, ''), COALESCE(password_hash, '')",
                                {ticket_hash});

    if (taken.empty())
    {
        return {};
    }

    const auto &row = taken.front();

    return {.check = CodeCheck::Done, .ticket = {*row[0], *row[1], *row[2], *row[3]}};
}

/**
 * A ticket that opens nothing
 */
std::string ansekai::auth::fake_ticket()
{
    return random_token(kTicketSize);
}
