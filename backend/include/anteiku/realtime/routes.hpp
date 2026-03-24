#pragma once

#include "anteiku/http/router.hpp"
#include "anteiku/players/players.hpp"
#include "anteiku/realtime/hub.hpp"

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string_view>

namespace anteiku::realtime
{
    // Add the routes of /api/realtime for game clients and /api/game/realtime for the panel
    void add_routes(http::Router &router);

    // Run a call of a game client, the channel is empty on a connection that can't hear changes
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token,
                               const std::shared_ptr<Channel> &channel);
} // namespace anteiku::realtime
