#pragma once

#include "ansekai/db/database.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace ansekai::auth
{
    struct User
    {
        std::string id;
        std::string email;
        std::string display_name;
        std::string plan;
        std::string username; // Only the admin has one
        bool is_admin = false;
        std::string hold;       // Empty, suspended or banned, a hold whose time passed is empty
        std::string hold_until; // ISO 8601 in UTC, empty while held means for good
        int access_epoch = 0;   // Goes up when everything that opens the account ends, what was proved before that opens nothing
    };

    // Result of a Google login
    enum class GoogleLogin
    {
        Done,
        EmailTaken // The email has a password account, joining them would let that password into this account
    };

    // Make the text lower case and check that it looks like an email, empty means that it doesn't
    std::string normalize_email(std::string_view email);

    // Create an account, empty means that the email is taken
    std::optional<User> create_user(db::Database &database, const std::string &email, const std::string &display_name,
                                    const std::string &password);

    // The same with a password hashed before, a sign up keeps only the hash while its code is on the way
    std::optional<User> create_user_hashed(db::Database &database, const std::string &email, const std::string &display_name,
                                           const std::string &password_hash);

    // Find an account by its id, empty when there is none
    std::optional<User> find_user(db::Database &database, const std::string &user_id);

    // Check a password, the name is an email or the username of the admin, empty means that it or the password is wrong
    std::optional<User> verify_login(db::Database &database, const std::string &name, const std::string &password);

    // Create the admin, empty means that the name is taken
    std::optional<User> create_admin(db::Database &database, const std::string &username, const std::string &password);

    // Find or create the account of a Google user
    GoogleLogin google_user(db::Database &database, const std::string &google_id, const std::string &email,
                            const std::string &display_name, User &user);

    // Open a session and get its token, only the cookie of the browser has this token. Empty when the access of the account ended after this user was read,
    // like a new password that came while the old one was checked
    std::optional<std::string> create_session(db::Database &database, const User &user);

    // End everything that opens the account: its sessions but the one of the token to keep, the codes and tickets on their way, and what programs hold.
    // Part of the transaction that changes the password or the email
    void close_access(db::Database &database, const std::string &user_id, std::string_view keep = {});

    // Get the user of a token
    std::optional<User> session_user(db::Database &database, std::string_view token);

    // Close the session of a token
    void delete_session(db::Database &database, std::string_view token);
} // namespace ansekai::auth
