#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/ready.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json_fwd.hpp>

#include <stop_token>
#include <string>

// The main's side of the addresses of ours. It knows the names, the testers and the limits, hands the mails of all games to Amazon, and hears what became of
// them. A bad mail of one developer costs the good name of all of them, so everything here is counted before a mail goes and looked at after it went
namespace ansekai::game_mail::post
{
    // The config must live as long as the server
    void configure(const core::Config &config);

    // Is the switch of the admin on and the check behind it good. The panel shows nothing of all this otherwise
    bool open();

    // Hand one mail to Amazon. The member is the server that calls, empty for this one: only the home of a game sends for it. The mail has the fields game,
    // token, kind (text, code or test), proven, senderName, to, subject, text, html, pictures, unsubscribe and replyTo. What isn't in it is decided here: the
    // address it comes from, whose it is and whether it goes at all
    Handed send(const nlohmann::json &mail, const std::string &member);

    // Take the name before the @ for a game: "address" comes back, or "error". A game that has one gets that one back, until its first mail it may still change
    nlohmann::json take_name(const nlohmann::json &wish, const std::string &member);

    // A game was deleted: its name is free when nobody ever got a mail from it, else it rests
    void release_name(db::Database &database, const std::string &game_id);

    // Everything the settings of a game show about its address and about the account of its developer
    nlohmann::json overview(db::Database &database, const std::string &user_id, const std::string &email, const std::string &game_id);

    // Hold back the mails of a developer: texts, all, or empty to let them go again. Its games on other servers hear it
    void stop(db::Database &database, const std::string &user_id, const std::string &level, const std::string &why);

    // For the page Mail of the admin: the switch, the check behind it, our account at Amazon and what came back in a week
    nlohmann::json admin_view(db::Database &database);

    // The admin looked at what came back, everybody goes on and it counts from here
    void count_from_now(db::Database &database);

    // Send the two mails of a check. It is good once both of them came back, that takes some seconds
    void check();

    // Turn the switch, on only after a good check with these settings. False when it stays off
    bool turn(db::Database &database, bool on);

    // The server stops: no mail begins any more, and before its end it waits until none is on its way to Amazon
    void close_door();
    void wait_until_quiet();

    // Look at Amazon, hear what became of the mails, hold back who has to be, on the current thread until the stop
    void run(std::stop_token stop);

    // The routes of developers, of the admin and of the other servers
    void add_routes(http::Router &router);
} // namespace ansekai::game_mail::post
