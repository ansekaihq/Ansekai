#pragma once

#include "ansekai/db/database.hpp"

#include <optional>
#include <string>

// Codes that go to an email: every sign in, every sign up and a new password wait for one
// The browser holds a ticket and the inbox holds the code, only both together open the step. A code is of its email: any ticket of the same step takes it
namespace ansekai::auth
{
    // What a code is for, a code of one never opens another
    namespace codes
    {
        inline constexpr const char *kSignIn = "sign_in";
        inline constexpr const char *kSignUp = "sign_up";
        inline constexpr const char *kReset = "reset";
        inline constexpr const char *kEmail = "email"; // A new email of an account that is signed in
    } // namespace codes

    // What waits for a code, a sign up keeps its name and the hash of its password here until the code comes
    struct CodeTicket
    {
        std::string email;
        std::string user_id; // Empty for a sign up
        std::string display_name;
        std::string password_hash;
        int access_epoch = 0; // Of the account when the code was asked for, a code from before its access ended opens nothing
        std::string came_from = {}; // The label of the link that brought a sign up here
    };

    enum class CodeCheck
    {
        Done,
        Wrong, // The ticket may try again
        Gone   // Unknown, expired, used or tried too often
    };

    struct CodeResult
    {
        CodeCheck check = CodeCheck::Gone;
        CodeTicket ticket;
    };

    // Mail a new code and get the ticket for it. An email that got enough mails lately gets no other one, the ticket takes the code of the newest
    std::string send_code(db::Database &database, const char *purpose, const CodeTicket &ticket);

    // In place of a code to an email that has an account: the answer looks like a code was sent, the owner reads that the account is there.
    // It counts like a code, no code opens its ticket
    std::string send_taken(db::Database &database, const char *purpose, const std::string &email);

    // Check a code against its ticket, a right one is used up
    CodeResult check_code(db::Database &database, const char *purpose, const std::string &ticket, const std::string &code);

    // Eight letters no two of which look alike, 40 random bits
    std::string new_code();

    // The letters of a code as somebody types or pastes it: with a space, in small letters
    std::string letters_of(const std::string &code);

    // The same code as a mail shows it, in two halves
    std::string shown_code(const std::string &code);

    // A ticket no code opens, where telling that an email has no account would give it away
    std::string send_nothing(db::Database &database, const char *purpose, const std::string &email);
} // namespace ansekai::auth
