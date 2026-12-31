#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ansekai::http
{
    // Most bytes of a request, bigger ones are refused
    inline constexpr std::size_t kMaxRequestSize = 16 * 1024;

    // No body is this big, a sum of sizes under it never runs over
    inline constexpr uint64_t kMaxBodySize = uint64_t(1) << 48;

    // Server code and its Kumi graph need more, only the routes under these paths take it: 64 KB of code and 512 KB of graph fit
    inline constexpr std::size_t kMaxLargeRequestSize = 640 * 1024;
    // Routes that take code or long text, a POST to them reaches the bigger limit
    inline constexpr std::array<std::string_view, 14> kLargeRequestPaths = {
        "/api/game/plugins",
        "/api/game/loops",
        "/api/game/rooms",     // Room templates
        "/api/game/mail",      // Templates and their pictures
        "/api/game/content",   // Texts in many languages, a CSV comes at once
        "/api/admin/content",  // The whole landing page in two languages
        "/api/admin/docs",     // A page of the docs
        "/api/account/avatar", // The picture of an account, its route takes at most 256 KB
        "/mcp",                // An AI assistant saves code through it like the panel does
        "/api/network/rooms",  // The code of a room and the writes of many, when a call between servers goes over HTTP
        "/api/network/data",
        "/api/network/usage",  // What the accounts of a server use, many of them in one call
        "/api/network/mail",   // A mail with its pictures on its way to the main
        "/api/admin/jams/logo",
    };

    enum class ParseStatus
    {
        Done,       // A whole request is ready
        Incomplete, // More bytes are needed
        Invalid,    // It is not HTTP
        TooLarge,   // It is above kMaxRequestSize
        Unsupported // Valid HTTP that this server doesn't speak, like chunked bodies
    };

    // Everything points to the bytes that were parsed, they must stay alive
    struct Request
    {
        std::string_view method;
        std::string_view path; // Without the query
        std::string_view query;
        std::string_view body;
        std::vector<std::pair<std::string_view, std::string_view>> headers;
        bool secure = false; // It came through TLS, the server sets this after parsing
        std::string peer = {}; // Address of the client, the server sets this after parsing too

        // Get the value of a header, names are not case sensitive
        std::string_view header(std::string_view name) const;

        // Does the client want to use this connection again
        bool keep_alive() const;

        // Get a value of the Cookie header
        std::string_view cookie(std::string_view name) const;

        // Get a value of the query, percent escapes are decoded
        std::string query_value(std::string_view name) const;
    };

    struct ParseResult
    {
        ParseStatus status;
        std::size_t consumed; // Bytes of this request
    };

    // Read the first request of the bytes
    ParseResult parse_request(std::string_view data, Request &request);

    // Read only the line and the headers, a streaming route takes its body in pieces so it has no size limit
    // Consumed counts the head, body_size is what Content-Length says
    ParseResult parse_head(std::string_view data, Request &request, uint64_t &body_size);
} // namespace ansekai::http
