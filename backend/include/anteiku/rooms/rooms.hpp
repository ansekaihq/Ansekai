#pragma once

#include "anteiku/core/config.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/http/router.hpp"
#include "anteiku/link/sessions.hpp"
#include "anteiku/players/players.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace anteiku::realtime
{
    class Channel;
} // namespace anteiku::realtime

namespace anteiku::rooms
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
        std::string data = "null";               // JSON that the code of the room reads as anteiku.room.data
        std::vector<std::string> players;        // Only these can join when it isn't empty
        std::string region;                      // Empty is the region of this server
    };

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
    };

    std::vector<Summary> open_rooms(const std::string &game_id);

    // End every room of a game, for a game that was deleted or whose account is held
    void stop_game(const std::string &game_id);

    // Rooms live in memory, the records of the ones that were open when this server stopped say so at start
    void forget_lost(db::Database &database);

    // Check that a player may join an open room and give a ticket for its socket, the error is a code for the caller
    std::expected<std::string, std::string> join(const std::string &game_id, const std::string &room_id, const std::string &player_id);

    // An open room as JSON for a client, empty when it isn't open here
    std::optional<std::string> describe(const std::string &game_id, const std::string &room_id);

    // Count the memory of open rooms, write their logs and drop the TCP and UDP sessions they left, the ticker calls these
    void meter_memory();
    void flush_logs(db::Database &database);

    // A WebSocket for a room: the upgrade shows a ticket that the join gave out
    http::Response socket_accept(const http::Request &request, std::string &socket_game);
    std::string socket_message(const std::string &socket_game, const std::shared_ptr<realtime::Channel> &channel, std::string_view message);
    bool socket_closed(const std::string &socket_game);

    // The same over TCP or UDP: a ticket gets a key over TLS, then the link server brings the messages
    http::Response open_link(const core::Config &config, const http::Request &request);
    std::string link_message(const std::string &socket_game, const std::shared_ptr<realtime::Channel> &channel, std::string_view message);
    void watch_sessions(link::SessionTable &table);

    // Run rooms.join or rooms.current for a signed in player, through HTTP or the socket of the game
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token);

    // Add the routes of /api/rooms for game clients and /api/game/rooms for the panel
    void add_routes(http::Router &router, const core::Config &config, link::SessionTable &sessions);
} // namespace anteiku::rooms
