#pragma once

#include "anteiku/http/router.hpp"
#include "anteiku/players/players.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>

namespace anteiku::plugins
{
    // Add the routes of /api/plugins for game clients and /api/game/plugins for the panel
    void add_routes(http::Router &router);

    // Get the settings that a call of an rpc follows, a plugin with its own settings has them under plugin:<id>
    // Every connection asks this before the gate, so a plugin of its own is let in or refused by its own rules
    players::GameAccess call_access(const players::GameAccess &general, const nlohmann::json &params);

    // Tell a client that this call has its own road, empty when it follows the module
    std::string lane_of(const players::GameAccess &access);

    // Run a call of a game client, every connection ends here
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token);

    // Tell the plugins of a game about an event, they run on their own threads so a slow one can't hold up a sign in
    void fire(const std::string &game_id, const std::string &hook, const std::string &player_id);

    // Start the jobs whose time came
    void run_due_jobs();
} // namespace anteiku::plugins
