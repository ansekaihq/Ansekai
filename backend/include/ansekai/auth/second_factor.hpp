#pragma once

#include "ansekai/auth/accounts.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <string>

// A second step after the password of an admin: a code of an authenticator app (TOTP of RFC 6238), or one of ten recovery codes.
// It needs no mail server, so a mail server that fails still doesn't lock out who fixes it
namespace ansekai::auth::second_factor
{
    // Does the account sign in with a second step
    bool required(db::Database &database, const std::string &user_id);

    // The password was right: a ticket the browser holds until the second step
    std::string ticket_for(db::Database &database, const User &user);

    // /api/auth/login/second and the settings of the admin side, the config must live as long as the router
    void add_routes(http::Router &router, const core::Config &config);
} // namespace ansekai::auth::second_factor
