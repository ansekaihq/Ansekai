#pragma once

#include "anteiku/db/database.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace anteiku::auth
{
    struct User
    {
        std::string id;
        std::string email;
        std::string display_name;
        std::string plan;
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

    // Check a password, empty means that the email or the password is wrong
    std::optional<User> verify_login(db::Database &database, const std::string &email, const std::string &password);

    // Find or create the account of a Google user
    GoogleLogin google_user(db::Database &database, const std::string &google_id, const std::string &email,
                            const std::string &display_name, User &user);

    // Open a session and get its token, only the cookie of the browser has this token
    std::string create_session(db::Database &database, const std::string &user_id);

    // Get the user of a token
    std::optional<User> session_user(db::Database &database, std::string_view token);

    // Close the session of a token
    void delete_session(db::Database &database, std::string_view token);
} // namespace anteiku::auth
