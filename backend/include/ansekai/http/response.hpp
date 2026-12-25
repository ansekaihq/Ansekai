#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ansekai::http
{
    struct Response
    {
        int status = 200;
        std::string content_type = "application/json";
        std::string body = {};
        std::vector<std::pair<std::string, std::string>> headers = {};
        std::optional<uint64_t> length = std::nullopt; // Only a streaming route sets it, its body comes in pieces after the head
        bool unheard = false;                          // It doesn't go out, the request ends when its client gives it up
    };

    // Make a response with a JSON error, code is for programs and it has no spaces
    Response error_response(int status, std::string_view code);

    // Make a redirect
    Response redirect_response(std::string location);

    // The server has no room for the request now, it didn't run and a client can send it again after Retry-After
    Response busy_response();

    // Thrown by work that has no room now, the router answers busy_response for it
    struct Busy : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // Thrown for a write that another server had and didn't answer: it may be done, so nobody may run it again by itself. The router answers connection_lost,
    // the code the SDKs give for a write whose connection broke
    struct AnswerLost : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // Get the reason text of a status
    std::string_view status_text(int status);

    // Get the text of the status line and the headers
    std::string response_head(const Response &response, bool keep_alive);
} // namespace ansekai::http
