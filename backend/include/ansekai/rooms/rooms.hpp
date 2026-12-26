#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/link/sessions.hpp"
#include "ansekai/players/players.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <map>
#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace ansekai::realtime
{
    class Channel;
} // namespace ansekai::realtime

namespace ansekai::rooms
{
    // A room ticks at one of these, the plan says how high it goes
    inline constexpr std::array<int, 8> kTickRates = {1, 2, 4, 8, 16, 32, 64, 128};
    inline constexpr int kMaxPlayers = 1000;
    inline constexpr int64_t kMaxLifetimeSeconds = 24 * 60 * 60;
    inline constexpr int64_t kDefaultLifetimeSeconds = 60 * 60;

    // The prefix of the game of a WebSocket that belongs to a room and not to the modules of a game
    inline constexpr std::string_view kSocketPrefix = "room:";

    // How the players of a room reach it, the template says it like the settings of a module
    struct Connection
    {
        std::string mode = "websocket"; // websocket, tcp or udp, a browser always takes the WebSocket
        std::string delivery = "reliable";
        std::string encryption = "chacha20_poly1305";
        std::string key_exchange = "tls";
    };

    // How a room is opened, from code, from the panel or by matching players
    struct Options
    {
        std::optional<int64_t> lifetime_seconds; // Empty takes the lifetime of the template
        std::string data = "null";               // JSON that the code of the room reads as ansekai.room.data
        std::vector<std::string> players;        // Only these can join when it isn't empty
        std::string region;                      // Empty is the first region the game picked for its rooms
        std::optional<std::chrono::steady_clock::time_point> give_up; // A run that opens it ends then, the server of a region gets no more time to answer
    };

    // The regions a game opens rooms in, the ones it picked as far as its plan allows, or the region of the game
    std::vector<std::string> regions_of(db::Database &database, const std::string &game_id);

    // Does a Solo game open rooms in every region, its owner pays for the ones above the plan from the balance
    bool extra_regions(db::Database &database, const std::string &game_id);

    // Open a room from the live version of a template, the error is a code for the caller
    std::expected<std::string, std::string> open(db::Database &database, const std::string &game_id, const std::string &template_name, const Options &options);

    // Let a player into a room and tell the player about it, false when there is no such open room
    bool add_player(db::Database &database, const std::string &game_id, const std::string &room_id, const std::string &player_id);

    // End a room, the result is JSON and goes to its record, false when it wasn't open
    bool close(const std::string &game_id, const std::string &room_id, const std::string &reason, const std::string &result = "null");

    // The open rooms of a game
    struct Summary
    {
        std::string id;
        std::string template_name;
        int players = 0;
        std::string region;
        std::string node;
    };

    std::vector<Summary> open_rooms(const std::string &game_id);

    // The rooms that run on this server now and their players, by game, for the graphs
    struct Count
    {
        int64_t rooms = 0;
        int64_t players = 0;
    };

    std::map<std::string, Count> counts_here();

    // Bytes the rooms here sent to their players and got from them since the last call: all of them, and by game of the rooms of games of this server
    struct Bytes
    {
        struct Both
        {
            int64_t sent = 0;
            int64_t received = 0;
        };

        int64_t sent = 0;
        int64_t received = 0;
        std::map<std::string, Both> games;
    };

    Bytes take_bytes();

    // End every room of a game, for a game that was deleted or whose account is held
    void stop_game(const std::string &game_id);

    // Rooms live in memory, the records of the ones that were open when this server stopped say so at start
    void forget_lost(db::Database &database);

    // The rooms that run on this server now, the ones of games of other servers too
    int64_t running();

    // A server that stops ends its rooms first: each runs stop of its code and tells its home, for at most this long
    void stop_all(std::chrono::milliseconds at_most);

    // Where a player connects to a room: the ticket, and the address of the server of the room when it isn't this one
    struct Entry
    {
        std::string ticket;
        std::string url;
        nlohmann::json webtransport = nullptr; // The port and maybe the hash of the certificate, null when the server of the room has no WebTransport
    };

    // Check that a player may join an open room and give a ticket for its socket, the error is a code for the caller
    // A room on another server gives the ticket there
    std::expected<Entry, std::string> join(const std::string &game_id, const std::string &room_id, const std::string &player_id);

    // An open room as JSON for a client, empty when it isn't open
    std::optional<std::string> describe(const std::string &game_id, const std::string &room_id);

    // The other side of a room that runs on this server for a game of another one
    // Start it from what the home sent, the error is a code for the home
    std::expected<void, std::string> start_remote(const nlohmann::json &spec, const std::string &home);

    // Close a room of this server by its id, the home asked for it
    void close_here(const std::string &room_id, const std::string &reason);

    // Does a room of this server run for a game of that home, only its home lets players in or closes it
    bool homed_by(const std::string &room_id, const std::string &home);

    // What every room here tells its home since the last time, by the name of the home: players, use, logs and the rooms that ended
    // Homes that are busy with their last beat are left out, what their rooms did comes with the next one
    std::map<std::string, nlohmann::json> collect_beats(const std::set<std::string> &busy = {});

    // Put back what a beat carried when the home didn't take it, the use and the ends must not get lost
    void return_beat(const std::string &home, const nlohmann::json &beat);

    // Count the memory of open rooms, write their logs and drop the TCP and UDP sessions they left, the ticker calls these
    void meter_memory();
    void flush_logs(db::Database &database);

    // A WebSocket for a room: the upgrade shows a ticket that the join gave out
    http::Response socket_accept(const http::Request &request, std::string &socket_game);
    // A binary message is a packet of the binary format of rooms, its answer is binary too and empty when it has none
    std::string socket_message(const std::string &socket_game, const std::shared_ptr<realtime::Channel> &channel, std::string_view message, bool binary);

    // The upgrade of a socket with the ticket of a room, checked in memory on the network thread; empty when it has no ticket
    std::optional<http::Response> socket_accept_quick(const http::Request &request, std::string &socket_game);

    // An input, an ack or a pong of a WebSocket goes to its room on the network thread, without the thread pool
    // Empty means that the message needs the pool, like a hello or a call; an empty answer means nothing goes back
    std::optional<std::string> socket_quick(const std::string &socket_game, std::string_view message, bool binary);

    // The game a socket counts for: a socket of a room for the game of the room, one of the modules for its own
    std::string game_of_socket(const std::string &socket_game);

    // Busy for a message of a WebSocket that the server had no room for: a reply with its id to a call, nothing to what needs no reply
    // The text format is the one of every WebSocket of a game, the binary one is of rooms
    std::string socket_refusal(std::string_view message, bool binary);
    bool socket_closed(const std::string &socket_game);

    // The same over WebTransport: the CONNECT shows the ticket to socket_accept, then the packets are binary and the state goes in datagrams
    std::string session_message(const std::string &socket_game, const std::shared_ptr<realtime::Channel> &channel, std::string_view message);

    // The same over TCP or UDP: a ticket gets a key over TLS, then the link server brings the messages
    http::Response open_link(const core::Config &config, const http::Request &request);
    std::string link_message(const std::string &socket_game, const std::shared_ptr<realtime::Channel> &channel, std::string_view message);

    // How a message of a link stands in line, a move doesn't wait for a call
    link::Turn link_turn(std::string_view message);

    // Like socket_quick for a move, an ack or a pong of a link, empty for anything else
    std::optional<std::string> link_quick(const std::string &socket_game, std::string_view message);

    // Busy for a message of a link that finds no room, of a room or of a module
    std::string link_refusal(std::string_view message);

    void watch_sessions(link::SessionTable &table);

    // Run rooms.join or rooms.current for a signed in player, through HTTP or the socket of the game
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token);

    // Add the routes of /api/rooms for game clients and /api/game/rooms for the panel
    void add_routes(http::Router &router, const core::Config &config, link::SessionTable &sessions);
} // namespace ansekai::rooms
