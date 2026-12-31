#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <chrono>
#include <expected>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

namespace ansekai::network::homes
{
    // The member a new game goes to, it stays there for life
    struct Placement
    {
        std::string name;
        std::string region;
    };

    // What a ticket of the main allows: one user on one game of one member, for a short time
    // A dash in place of the user or the game is a ticket of the main itself, like asking for usage
    struct Ticket
    {
        std::string user;
        std::string game;
        bool person = true; // Someone in the panel, not a deploy key or the token of a program
    };

    // The answer of a member
    struct Answer
    {
        long status = 0;
        std::string content_type;
        std::string body;
    };

    // Call a member from the main, the error is the answer for the panel when the member doesn't answer or is too busy
    // A member that stopped answering is left alone for a while, and only a few calls wait on one member at once
    std::expected<Answer, http::Response> call_member(const std::string &home, std::string_view method, std::string_view path, std::string_view body,
                                                      std::string_view content_type, const std::string &ticket);

    // May this server ask a member now: false while the member rests, a few calls in a row to it got no answer
    // For the calls between servers that don't go through call_member, like the data and the signals of rooms; they rest apart from the calls of the panel
    bool may_ask(const std::string &member);

    // How such a call went. After 3 without an answer in a row the member rests for 10 s, then one more without an answer lets it rest again
    void asked(const std::string &member, bool answered);

    // Did a call of asked() get an answer from the member since then
    bool answered_since(const std::string &member, std::chrono::steady_clock::time_point moment);

    // What the calls of this server to a member did since it started
    struct CallStats
    {
        int64_t calls;
        int64_t failed;
        int64_t average_ms;   // Of the calls that got an answer
        int64_t in_flight;
        int64_t left_alone;   // Seconds until this server tries the member again, 0 when it does now
        int64_t last_failure; // Milliseconds since 1970, 0 when none failed
    };

    // The calls to every member by its name
    std::map<std::string, CallStats> call_stats();

    // Sign a ticket for a member, only the main has the private key
    std::string ticket(const std::string &user_id, const std::string &game_id, const std::string &home, std::chrono::seconds life, bool person = true);

    // The ticket of a request in the X-Ansekai-Ticket header or the ticket query, checked against the public key of the main
    // A ticket for another member or an old one is no ticket, it doesn't block
    std::optional<Ticket> read_ticket(const http::Request &request);

    // Sign a ticket for one call of the main on a member, like create or drop: the panel never gets one, so a ticket of the panel opens none of these
    std::string member_ticket(std::string_view purpose, const std::string &user_id, const std::string &game_id, const std::string &home, std::chrono::seconds life);

    // The ticket of a call of the main for exactly this purpose, empty for any other ticket
    std::optional<Ticket> read_member_ticket(const http::Request &request, std::string_view purpose);

    // The game a request of the panel is about: the id and the gameId of the query and the gameId of a JSON body
    // Empty when it names none, or names two that differ: a check of one game must never let a handler work on another
    std::string request_game(const http::Request &request);

    // Does a request name two different games, the id of its query and the gameId of its body for one
    bool games_differ(const http::Request &request);

    // On the main: a request of the panel for a game on another member goes there, empty means that it runs here
    // What comes back is data under the address of the main, JSON or the bytes of a file, never a page: a browser runs nothing a node sends
    std::optional<http::Response> forward(const http::Request &request);

    // On the main: a game client that came here for a game on another member learns its home, it doesn't block
    std::optional<http::Response> misdirected(const http::Request &request);

    // Remember the keys of games on other members and who is in the network, at start
    void load(db::Database &database);

    // Remember who is in the network: when a member joins or is taken out, and in the jobs of run()
    void load_members(db::Database &database);

    // Pick the healthy member of a region with the fewest games among those that take new ones. Without a region it is the one of this server, or the
    // region whose server is here the longest while none of this one takes new games. The error says that the region, or every one of them, is closed
    std::expected<Placement, http::Response> place(db::Database &database, const std::string &region);

    // Does the member still take new games in this region, asked in the transaction that writes the game: it stays like that until the transaction ends,
    // so a server that was switched off gets no game anymore once the switch answered
    bool hold(db::Database &database, const Placement &placement);

    // The region of a game that names none, empty while no server takes new games
    std::string default_region(db::Database &database);

    // A game the main wrote as pending is written on its home, then it is ready, empty means that it worked
    // A home that didn't answer leaves it pending, the jobs of run() try again and drop it after a while
    std::optional<http::Response> open_remote(db::Database &database, const std::string &home, const std::string &game_id);

    // Tell the home of a deleted game to stop it, false leaves it to the jobs of run() to try again
    bool stop_remote(db::Database &database, const std::string &home, const std::string &game_id, const std::string &owner_id);

    // Tell the members with games of an account about its new plan or hold
    // A member that doesn't take it now gets it from the jobs of run() when it answers again, the main remembers what every home took
    void push_user(db::Database &database, const std::string &user_id);

    // Give one home the account as it is now, false when the home didn't take it
    bool deliver_account(db::Database &database, const std::string &user_id, const std::string &home);

    // Is it a member of the network, from memory: known before the first request comes, and while the database is away
    bool in_network(const std::string &member);

    // Is the home of a game down as far as gossip knows, or no member of the network anymore: nobody asks such a server or sends anyone there
    bool down(const std::string &home);

    // The jobs of the main on the current thread until the stop: games that stayed pending
    void run(std::stop_token stop);

    // Add /api/regions, /api/game/ticket and the routes that members call on each other
    void add_routes(http::Router &router);
} // namespace ansekai::network::homes
