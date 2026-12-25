#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/request.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <expected>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

// Rooms of a game can run on any server of the network, these are the calls between the home of the game and the server of a room
// A call is signed with the key of gossip that every member has, so any member can call any other, not only the main
namespace ansekai::rooms::network
{
    // The answer of another member, status 0 when it didn't answer
    struct Failure
    {
        long status = 0;
        nlohmann::json body;
        bool may_have_run = false; // The member had the call and its answer is missing, only a call that may run twice goes again
    };

    // Sign a call and send it to a member, the body of a good answer comes back
    // The time is for the whole call: the transport of the network and HTTP after it share it. A call runs once at most: HTTP only takes one the
    // member never had, or one that does nothing the second time
    std::expected<nlohmann::json, Failure> call(const std::string &member, std::string_view path, const nlohmann::json &body,
                                                std::chrono::milliseconds timeout = std::chrono::seconds(10));

    // A list too long for one call in parts that fit one, in their order. A call over HTTP takes the least of all ways, so they fit that one
    std::vector<nlohmann::json> parts(const nlohmann::json &list);

    // Bytes of a list one call carries, a single entry may be bigger than what is left of it
    inline constexpr std::size_t kMaxCallList = 400 * 1024;

    // The member that signed a call, empty when the signature is wrong or too old
    std::optional<std::string> caller(const http::Request &request);

    // Did a member answer the start of a room: after one without an answer it is quiet for ten seconds, no other start goes there and another member
    // of its region is picked when there is one. With a game it is quiet only for the rooms of that one
    void set_quiet(const std::string &member, bool quiet, const std::string &game = "");
    bool is_quiet(const std::string &member, const std::string &game = "");

    // A healthy member of a region that isn't this server for a room of a game, empty when there is none
    std::optional<std::string> pick(db::Database &database, const std::string &region, const std::string &game);

    // The regions of the network with their servers and a server to ping, this server is under the address of the site
    nlohmann::json regions(db::Database &database);

    // Where clients reach a member
    std::string address(const std::string &member);

    // Beats, lost rooms and matching on the current thread until the stop
    void run(std::stop_token stop);

    // The file of a world from the home of its game, in pieces a call carries; the home gives it only to a member that runs a room with it
    std::optional<std::string> fetch_world(const std::string &home, const std::string &game_id, const std::string &hash);

    // Send the beats now, a server that stops tells the homes of its rooms that they ended
    void send_beats_now();

    // Add the routes that members call on each other for rooms
    void add_routes(http::Router &router);
} // namespace ansekai::rooms::network
