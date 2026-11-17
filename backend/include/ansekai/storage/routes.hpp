#pragma once

#include "ansekai/http/router.hpp"
#include "ansekai/http/stream.hpp"
#include "ansekai/players/players.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <expected>
#include <memory>
#include <string_view>

namespace ansekai::storage
{
    // Add the routes of /api/storage for game clients and /api/game/storage for the panel
    // The bytes of a file move over HTTP, a WebSocket of their own or a stream of WebTransport, the other calls work on every connection
    void add_routes(http::Router &router);

    // A file over a WebSocket or a stream of WebTransport: the head is JSON that says what, then the bytes go like the body of HTTP
    // {"method":"upload","key","token","size","name","access","folder","id","contentType"} or {"method":"download","key","token","id","offset","length"}
    // It runs on the thread pool, body_size is set to the bytes of an upload, a response means no
    std::expected<std::shared_ptr<http::Exchange>, http::Response> open_tunnel(std::string_view head, const std::string &peer, bool secure, http::StreamContext context,
                                                                             uint64_t &body_size);

    // Where the bytes of files of a game client go, from the settings and the connection of its module
    std::string file_road(const players::GameAccess &access);

    // Run a call of a game client, a public file answers without a player
    http::Response client_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params, std::string_view token);

    // Run a call of a plugin, it stands on the side of the server so it reaches every file of its game
    http::Response server_call(const players::GameAccess &access, std::string_view method, const nlohmann::json &params);
} // namespace ansekai::storage
