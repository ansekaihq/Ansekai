#pragma once

#include "anteiku/cache/cache.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/http/router.hpp"
#include "anteiku/players/players.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>

namespace anteiku::cache
{
    // Add the routes of /api/cache for game clients and /api/game/cache for the panel
    void add_routes(http::Router &router);

    // The account of a game and what its plan gives the cache, the room on disk is only asked for a write to disk
    Owner owner_of(db::Database &database, const std::string &game_id, Tier tier);

    // Turn the end of a key into the text of an answer, null when it never runs out
    nlohmann::json expiry_json(int64_t expires_at);

    // Run a call of a game client, every connection ends here
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token);
} // namespace anteiku::cache
