#pragma once

#include "ansekai/auth/accounts.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/http/router.hpp"

#include <optional>
#include <string>

// A second step after the password of an admin: a code of an authenticator app (TOTP of RFC 6238), or one of ten recovery codes.
// It needs no mail server, so a mail server that fails still doesn't lock out who fixes it
namespace ansekai::auth::second_factor
{
    // Does the account sign in with a second step
    bool required(db::Database &database, const std::string &user_id);

    // The first step was right: a ticket the browser holds until the second step. With the password when that is what it was, not Google or the inbox
    std::string ticket_for(db::Database &database, const User &user, bool with_password = false);

    // Which codes stand for the second step where an admin proves itself again
    enum class Codes
    {
        App,           // Six digits of the app and nothing else
        AppOrRecovery // Also a recovery code, for whoever lost the phone
    };

    // Ask an admin that is signed in for its password and its code again, empty means that both are right. A code is used up by it.
    // Wrong ones of both count together under a count of their own, so they never close the sign in: after ten the admin waits and every admin gets a mail
    std::optional<http::Response> ask(db::Database &database, const User &admin, const std::string &password, const std::string &code, Codes codes = Codes::App);

    // The same for the code of the app alone, where the password was checked already
    std::optional<http::Response> ask_app(db::Database &database, const User &admin, const std::string &code);

    // /api/auth/login/second and the settings of the admin side, the config must live as long as the router
    void add_routes(http::Router &router, const core::Config &config);
} // namespace ansekai::auth::second_factor
