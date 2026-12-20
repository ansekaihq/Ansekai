#pragma once

#include "ansekai/auth/accounts.hpp"
#include "ansekai/http/router.hpp"

#include <optional>

// Deploy keys: a team gives one to a tool like the CLI, it reaches the code of one game and only what its scopes allow
// read lists and reads plugins, room templates, loops and worlds, write makes and saves them and uploads a world, publish puts a version live or back,
// delete deletes them
namespace ansekai::auth
{
    // The owner of the game of the key in the Authorization header, when this request is one the key may make
    // Any other path, another game or a scope the key lacks is no user at all
    std::optional<User> deploy_user(const http::Request &request);

    // The keys of a game on the panel, and /api/deploy/whoami for the tool that holds one
    void add_deploy_key_routes(http::Router &router);
} // namespace ansekai::auth
