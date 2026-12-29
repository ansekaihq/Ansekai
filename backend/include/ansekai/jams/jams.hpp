#pragma once

#include "ansekai/auth/plans.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <stop_token>
#include <string>

// Game jams this server helps: each one gives who joined it a place for one more game, and the game in that place has the limits of the jam until it is over.
// The plan of the account stays as it is, nothing is sold. The admin makes the jams on the main, a node only knows the limits a game has
namespace ansekai::jams
{
    // The place an account has in a jam that runs
    struct Place
    {
        std::string jam_id;
        std::string jam_name;
        std::string game_id; // The game in it, empty while it is free
        std::string game_name;
    };

    // What becomes of an account that asks for a place in a jam
    enum class Entry
    {
        In,      // It has one, maybe since before
        Removed, // The admin took it out, it can't come back by itself
        Closed,  // The jam takes nobody new any more, or it is over
        Full
    };

    // The config must live as long as the server
    void configure(const core::Config &config);

    // A plan with what the jam of a game adds, extra is games.extra_limits. Each limit is the higher one of the two, none after the end
    auth::Plan lifted(auth::Plan plan, const std::string &extra);

    // What a game may do: the plan of its account, with its jam
    auth::Plan plan_of(db::Database &database, const std::string &game_id);

    // The place of an account in a jam by the short name of the jam, empty when it isn't in it or the jam is over
    // Only inside a transaction that holds the row of the account, nobody can take the place or the account out of the jam until it ends
    std::optional<Place> place_of(db::Database &database, const std::string &user_id, const std::string &slug);

    // Put a game of the account into its place in a jam, whichever place it had before. Without a jam it goes back to the plan. The limits follow with settle()
    void put(db::Database &database, const std::string &user_id, const std::string &jam_id, const std::string &game_id);

    // Write what the jam of a game adds to the plan, nothing for one without a jam
    void write_limits(db::Database &database, const std::string &game_id);

    // What the panel says about an account: "places", how many games it may have on top of its plan, "free", the places without a game, and
    // "custom", what it has in place of its plan alone. Custom is null when no jam gives it more
    nlohmann::json standing_of(db::Database &database, const std::string &user_id, const std::string &plan);

    // For the settings of a game: "jam", the short name of the jam it is for or null, "jams", those the account can pick, "planLimits" and
    // "planFull", whether the plan has no room for one game more
    nlohmann::json choice_of(db::Database &database, const std::string &user_id, const std::string &plan, const std::string &game_id);

    // The jam a code opens for one account more, empty for a wrong code and for a jam that is full, closed or over. Only inside a transaction: the jam
    // is held until it ends, so the place that is free now is still there for the account that is made for it
    std::optional<std::string> opened_by(db::Database &database, const std::string &slug, const std::string &code);

    // Give an account a place in a jam, whoever let it in. Only inside a transaction: the jam is held until it ends, two who want the last place come one
    // after the other
    Entry enter(db::Database &database, const std::string &jam_id, const std::string &user_id);

    // Has a jam room for one more, not counting an account that may be in it. The caller holds the jam, and held it before it asks
    bool has_place(db::Database &database, const std::string &jam_id, const std::string &but = "");

    // The page of a jam with its code, empty when one of the two doesn't look like one. Nothing else may follow a sign in from here
    std::string path_of(const std::string &slug, const std::string &code);

    // Give every game, or those of one account, the limits of the jam it is in now. Its loops, the game limit of the plan and its other servers follow
    void settle(db::Database &database, const std::string &user_id = "");

    // On a node: the loops of games whose jam is over go back to the plan, also while the main is away
    void end_here(db::Database &database);

    // On the main: jams that are over give nothing any more, their people hear of the end some time before it, and the gifts of the admin go out.
    // On a node: end_here
    void run(std::stop_token stop);

    // Add /api/jam, /api/jams and /api/admin/jams
    void add_routes(http::Router &router);
} // namespace ansekai::jams
