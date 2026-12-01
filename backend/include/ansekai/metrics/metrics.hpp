#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

#include <chrono>
#include <stop_token>
#include <string>

// What the server does, counted where it happens: every minute the counts become a point of the graphs of the admin side and of each game,
// and /metrics shows them as they are to Prometheus. Counting is a few atomic adds, a game takes one short lock
namespace ansekai::metrics
{
    // A request that got its answer, from the moment it was read
    void request(int status, std::chrono::microseconds took);

    // A query of PostgreSQL
    void query(std::chrono::microseconds took, bool failed);

    // A call of a game client that reached a module, refused by a limit or not
    void game_call(const std::string &game_id, bool refused);

    // Something that went wrong for a game: a plugin that crashed, a call that failed on the server
    void game_error(const std::string &game_id);

    // A run of a plugin
    void game_run(const std::string &game_id, bool failed);

    // A step of a room or a loop, late when it took longer than the time it had; an empty game counts only for this server
    void tick(const std::string &game_id, std::chrono::microseconds took, bool late, bool failed);

    // Steps a room of a game of this server ran on another server, as its beat told; they count for the game, the other server counts them for itself
    void remote_ticks(const std::string &game_id, int64_t ticks, int64_t late, int64_t failed);

    // Bytes the players of a room of a game of this server sent and got on another server, as its beat told
    void remote_room_bytes(const std::string &game_id, int64_t sent, int64_t received);

    // Bytes that went to game clients, and bytes they wrote
    void game_bytes(const std::string &game_id, int64_t read, int64_t written);

    void configure(const core::Config &config);

    // Take a point every minute, sum the hours and forget the old ones, on the current thread until the stop
    void run(std::stop_token stop);

    // /metrics, the graphs of the admin side and of a game, and the call the main makes to the other members
    void add_routes(http::Router &router);
} // namespace ansekai::metrics
