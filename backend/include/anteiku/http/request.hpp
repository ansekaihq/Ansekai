#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anteiku::http
{
    // Most bytes of a request, bigger ones are refused
    inline constexpr std::size_t kMaxRequestSize = 16 * 1024;

    // The code of a plugin is the only thing that needs more, only the routes under this path take it
    inline constexpr std::size_t kMaxLargeRequestSize = 128 * 1024;
    // Routes that take code or long text, a POST to them reaches the bigger limit
    inline constexpr std::array<std::string_view, 5> kLargeRequestPaths = {
        "/api/game/plugins",
        "/api/game/loops",
        "/api/game/rooms",     // Room templates
        "/api/admin/content",  // The whole landing page in two languages
        "/api/admin/docs",     // A page of the docs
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
} // namespace anteiku::http
