#include "anteiku/http/response.hpp"

#include <format>
#include <utility>

/**
 * Get the reason text of a status
 */
std::string_view anteiku::http::status_text(int status)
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
anteiku::http::Response anteiku::http::error_response(int status, std::string_view code)
{
    return {.status = status, .body = std::format(R"({{"error":"{}"}})", code)};
}

/**
 * Make a redirect
 */
anteiku::http::Response anteiku::http::redirect_response(std::string location)
{
    return {.status = 302, .headers = {{"Location", std::move(location)}}};
}

/**
 * Get the text of the status line and the headers
 */
std::string anteiku::http::response_head(const Response &response, bool keep_alive)
{
    std::string head = std::format("HTTP/1.1 {} {}\r\n"
                                   "Content-Type: {}\r\n"
                                   "Content-Length: {}\r\n"
                                   "Connection: {}\r\n",
                                   response.status, status_text(response.status), response.content_type,
                                   response.length.value_or(response.body.size()), keep_alive ? "keep-alive" : "close");

    for (const auto &[name, value] : response.headers)
    {
        head += std::format("{}: {}\r\n", name, value);
    }

    head += "\r\n";

    return head;
}
