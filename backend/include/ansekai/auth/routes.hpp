#pragma once

#include "ansekai/auth/accounts.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

#include <optional>

namespace ansekai::auth
{
    // A form of another site can't send this type without asking the browser first
    bool is_json(const http::Request &request);

    // Get the user of the session cookie, it runs a query so it needs a blocking route
    std::optional<User> request_user(const http::Request &request);

    // A suspended account looks at its panel but changes nothing, empty means that the request can go on
    std::optional<http::Response> refuse_held(const http::Request &request);

    // Answer with the user and start a session in the cookie, proven when its password and its second step came a moment ago
    http::Response signed_in(const core::Config &config, const User &user, int status, bool proven = false);

    // A step that changes how an account signs in asks for its password again, a stolen session alone can't take it: empty means it is right
    // or the account has none. Guesses count like sign ins
    std::optional<http::Response> check_password(const http::Request &request, const std::string &user_id, const std::string &typed);

    // Has this browser signed in to the account before, by its email, the name of an admin or its id. Only paths under /api/auth get its cookie
    bool known_device(const http::Request &request, const std::string &name);

    // Add the routes of /api/auth, the config must live as long as the router
    void add_routes(http::Router &router, const core::Config &config);
} // namespace ansekai::auth
