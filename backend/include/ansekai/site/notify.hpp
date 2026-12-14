#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json.hpp>

#include <stop_token>
#include <string>

// What reaches a developer about its account: by email and in its own Telegram, each event on the channels it picked.
// Telegram is linked on the Account page through the bot of the alerts, the main reads what the bot hears
namespace ansekai::site::notify
{
    inline constexpr const char *kBalanceLow = "balance_low";         // What was added is down to an amount
    inline constexpr const char *kSpendFast = "spend_fast";           // The last hour cost more times the hours before
    inline constexpr const char *kTopup = "topup";                    // A top-up was paid
    inline constexpr const char *kRegionsStopped = "regions_stopped"; // Solo: more regions stopped at their amount
    inline constexpr const char *kGameStopped = "game_stopped";       // Solo: the game stopped at its amount

    // The settings of a user, the defaults filled in
    nlohmann::json settings_of(db::Database &database, const std::string &user_id);

    // Tell a user of an event on the channels it picked; once keeps the same event quiet until it is cleared
    void tell(db::Database &database, const std::string &user_id, const char *event, const std::string &title, const std::string &text, bool once = false);

    // The event can be told again
    void clear(db::Database &database, const std::string &user_id, const char *event);

    // On the main: read what the bot hears, /start with a code links a chat and /stop unlinks it
    void run_telegram(std::stop_token stop);

    // The Telegram of the Account page and the settings of what to hear of
    void add_routes(http::Router &router);
} // namespace ansekai::site::notify
