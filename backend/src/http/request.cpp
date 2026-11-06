#include "anteiku/http/request.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

/**
 * Usings
 */
using Request = anteiku::http::Request;
using ParseResult = anteiku::http::ParseResult;
using ParseStatus = anteiku::http::ParseStatus;

/**
 * Constants
 */
constexpr std::string_view kLineEnd = "\r\n";
constexpr std::string_view kHeaderEnd = "\r\n\r\n";

namespace
{
    bool equals_ignore_case(std::string_view left, std::string_view right)
    {
        return std::ranges::equal(left, right, [](unsigned char a, unsigned char b)
        {
            return std::tolower(a) == std::tolower(b);
        });
    }

    std::string_view trim(std::string_view text)
    {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        {
            text.remove_prefix(1);
        }

        while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        {
            text.remove_suffix(1);
        }

        return text;
    }

    // Read "GET /path?query HTTP/1.1"
    bool parse_request_line(std::string_view line, Request &request)
    {
        std::size_t first_space = line.find(' ');
        std::size_t last_space = line.rfind(' ');

        if (first_space == std::string_view::npos || first_space == last_space)
        {
            return false;
        }

        std::string_view target = line.substr(first_space + 1, last_space - first_space - 1);
        std::string_view version = line.substr(last_space + 1);

        if (first_space == 0 || !target.starts_with('/') || !version.starts_with("HTTP/1."))
        {
            return false;
        }

        std::size_t query = target.find('?');

        request.method = line.substr(0, first_space);
        request.path = target.substr(0, query);
        request.query = query == std::string_view::npos ? std::string_view() : target.substr(query + 1);

        return true;
    }

    bool parse_headers(std::string_view text, Request &request)
    {
        while (!text.empty())
        {
            std::size_t end = text.find(kLineEnd);
            std::string_view line = text.substr(0, end);
            std::size_t colon = line.find(':');

            if (colon == std::string_view::npos || colon == 0)
            {
                return false;
            }

            request.headers.emplace_back(line.substr(0, colon), trim(line.substr(colon + 1)));

            if (end == std::string_view::npos)
            {
                break;
            }

            text.remove_prefix(end + kLineEnd.size());
        }

        return true;
    }
} // namespace

/**
 * Get the value of a header
 */
std::string_view Request::header(std::string_view name) const
{
    for (const auto &[key, value] : headers)
    {
        if (equals_ignore_case(key, name))
        {
            return value;
        }
    }

    return {};
}

/**
 * Does the client want to use this connection again
 */
bool Request::keep_alive() const
{
    return !equals_ignore_case(header("Connection"), "close");
}

/**
 * Read the first request of the bytes
 */
ParseResult anteiku::http::parse_request(std::string_view data, Request &request)
{
    std::size_t header_end = data.find(kHeaderEnd);

    if (header_end == std::string_view::npos)
    {
        return {data.size() > kMaxRequestSize ? ParseStatus::TooLarge : ParseStatus::Incomplete, 0};
    }

    std::string_view head = data.substr(0, header_end);
    std::size_t line_end = head.find(kLineEnd);
    std::string_view line = head.substr(0, line_end);

    request = {};

    if (!parse_request_line(line, request))
    {
        return {ParseStatus::Invalid, 0};
    }

    if (line_end != std::string_view::npos && !parse_headers(head.substr(line_end + kLineEnd.size()), request))
    {
        return {ParseStatus::Invalid, 0};
    }

    if (!request.header("Transfer-Encoding").empty())
    {
        return {ParseStatus::Unsupported, 0};
    }

    std::size_t body_size = 0;
    std::string_view length = request.header("Content-Length");

    if (!length.empty())
    {
        auto [end, error] = std::from_chars(length.data(), length.data() + length.size(), body_size);

        if (error != std::errc() || end != length.data() + length.size())
        {
            return {ParseStatus::Invalid, 0};
        }
    }

    std::size_t body_start = header_end + kHeaderEnd.size();

    if (body_size > kMaxRequestSize - std::min(body_start, kMaxRequestSize))
    {
        return {ParseStatus::TooLarge, 0};
    }

    if (data.size() < body_start + body_size)
    {
        return {ParseStatus::Incomplete, 0};
    }

    request.body = data.substr(body_start, body_size);

    return {ParseStatus::Done, body_start + body_size};
}
