#pragma once

#include "ansekai/http/router.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/realtime/hub.hpp"

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <functional>
#include <string_view>

namespace ansekai::realtime
{
    // While one of these lives on a thread its changes wait, listeners must not hear what a transaction can still undo
    class HeldChanges
    {
    public:
        HeldChanges();

        // Destructor, what wasn't released is dropped
        ~HeldChanges();

        HeldChanges(const HeldChanges &) = delete;
        HeldChanges &operator=(const HeldChanges &) = delete;

        // Tell the listeners
        void release();
    };

    // Run this once the changes of the thread are safe: at the release of the held changes, or now when nothing holds them
    void after_commit(std::function<void()> tell);

    // The same, once everything above ran: for what this thread waits for, nobody else hears of a change later for it
    void after_told(std::function<void()> last);

    // Does this thread hold its changes now, what it gives to after_commit runs later then or never
    bool holding();

    // Add the routes of /api/realtime for game clients and /api/game/realtime for the panel
    void add_routes(http::Router &router);

    // Run a call of a game client, the channel is empty on a connection that can't hear changes
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token,
                               const std::shared_ptr<Channel> &channel);

    // Run a call of a plugin, it stands on the side of the server so the rules don't apply
    http::Response server_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params);
} // namespace ansekai::realtime
