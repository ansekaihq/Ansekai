#include "ansekai/http/response.hpp"

#include <algorithm>
#include <format>
#include <utility>

/**
 * Get the reason text of a status
 */
std::string_view ansekai::http::status_text(int status)
{
    switch (status)
    {
    case 200:
        return "OK";
    case 201:
        return "Created";
    case 302:
        return "Found";
    case 400:
        return "Bad Request";
    case 401:
        return "Unauthorized";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 409:
        return "Conflict";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    case 501:
        return "Not Implemented";
    case 503:
        return "Service Unavailable";
    default:
        return "Unknown";
    }
}

/**
 * Make a response with a JSON error
 */
ansekai::http::Response ansekai::http::error_response(int status, std::string_view code)
{
    return {.status = status, .body = std::format(R"({{"error":"{}"}})", code)};
}

/**
 * Make a redirect
 */
ansekai::http::Response ansekai::http::redirect_response(std::string location)
{
    return {.status = 302, .headers = {{"Location", std::move(location)}}};
}

/**
 * Make the answer of a full queue
 */
ansekai::http::Response ansekai::http::busy_response()
{
    // A launch where hundreds of players start at once waits a second here instead of showing them an error
    Response response = error_response(503, "busy");

    response.headers.emplace_back("Retry-After", "1");

    return response;
}

/**
 * Get the text of the status line and the headers
 */
std::string ansekai::http::response_head(const Response &response, bool keep_alive)
{
    std::string head = std::format("HTTP/1.1 {} {}\r\n"
                                   "Content-Length: {}\r\n"
                                   "Connection: {}\r\n",
                                   response.status, status_text(response.status), response.length.value_or(response.body.size()), keep_alive ? "keep-alive" : "close");

    // A value may have come from a request, like the address a client is sent on to, or from another server, like the type of what it sent:
    // a line break in it would start another header
    auto add = [&head](std::string_view name, std::string_view value)
    {
        std::string line = std::format("{}: {}", name, value);

        std::ranges::replace_if(line, [](unsigned char letter) { return letter < 0x20 || letter == 0x7f; }, ' ');
        head += line + "\r\n";
    };

    add("Content-Type", response.content_type);

    for (const auto &[name, value] : response.headers)
    {
        add(name, value);
    }

    head += "\r\n";

    return head;
}
