#include "anteiku/http/response.hpp"

#include <format>

/**
 * Get the reason text of a status
 */
std::string_view anteiku::http::status_text(int status)
{
    switch (status)
    {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    case 501:
        return "Not Implemented";
    default:
        return "Unknown";
    }
}

/**
 * Get the text of the status line and the headers
 */
std::string anteiku::http::response_head(const Response &response, bool keep_alive)
{
    return std::format("HTTP/1.1 {} {}\r\n"
                       "Content-Type: {}\r\n"
                       "Content-Length: {}\r\n"
                       "Connection: {}\r\n"
                       "\r\n",
                       response.status, status_text(response.status), response.content_type, response.body.size(),
                       keep_alive ? "keep-alive" : "close");
}
