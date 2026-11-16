#pragma once

#include "ansekai/http/router.hpp"
#include "ansekai/players/players.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string_view>

namespace ansekai::storage
{
    // Add the routes of /api/storage for game clients and /api/game/storage for the panel
    // The bytes of a file only move over HTTP, the other calls work on every connection
    void add_routes(http::Router &router);

    // Run a call of a game client, a public file answers without a player
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token);

    // Run a call of a plugin, it stands on the side of the server so it reaches every file of its game
    http::Response server_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params);
} // namespace ansekai::storage
