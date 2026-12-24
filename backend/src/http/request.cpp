#include "ansekai/http/request.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

/**
 * Usings
 */
using Request = ansekai::http::Request;
using ParseResult = ansekai::http::ParseResult;
using ParseStatus = ansekai::http::ParseStatus;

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

    int hex_value(char digit)
    {
        if (digit >= '0' && digit <= '9')
        {
            return digit - '0';
        }

        int lower = std::tolower(static_cast<unsigned char>(digit));

        return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
    }

    // Bad escapes stay as they are
    std::string percent_decode(std::string_view text)
    {
        std::string decoded;

        for (std::size_t index = 0; index < text.size(); index++)
        {
            int high = text[index] == '%' && index + 2 < text.size() ? hex_value(text[index + 1]) : -1;
            int low = high >= 0 ? hex_value(text[index + 2]) : -1;

            if (low >= 0)
            {
                decoded.push_back(static_cast<char>(high * 16 + low));
                index += 2;
            }
            else
            {
                decoded.push_back(text[index] == '+' ? ' ' : text[index]);
            }
        }

        return decoded;
    }

    // A line of a head ends with CR LF, neither of the two nor any other control character stands inside one: another program that reads
    // the same bytes may see two lines there. A tab is a space
    bool plain_line(std::string_view line)
    {
        return std::ranges::none_of(line, [](unsigned char letter) { return (letter < 0x20 && letter != '\t') || letter == 0x7f; });
    }

    // Read "GET /path?query HTTP/1.1"
    bool parse_request_line(std::string_view line, Request &request)
    {
        std::size_t first_space = line.find(' ');
        std::size_t last_space = line.rfind(' ');

        if (first_space == std::string_view::npos || first_space == last_space || !plain_line(line))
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

            if (colon == std::string_view::npos || colon == 0 || !plain_line(line))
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
 * Get a value of the Cookie header
 */
std::string_view Request::cookie(std::string_view name) const
{
    std::string_view rest = header("Cookie");

    while (!rest.empty())
    {
        std::size_t end = rest.find(';');
        std::string_view pair = trim(rest.substr(0, end));
        std::size_t equals = pair.find('=');

        if (equals != std::string_view::npos && pair.substr(0, equals) == name)
        {
            return pair.substr(equals + 1);
        }

        if (end == std::string_view::npos)
        {
            break;
        }

        rest.remove_prefix(end + 1);
    }

    return {};
}

/**
 * Get a value of the query
 */
std::string Request::query_value(std::string_view name) const
{
    std::string_view rest = query;

    while (!rest.empty())
    {
        std::size_t end = rest.find('&');
        std::string_view pair = rest.substr(0, end);
        std::size_t equals = pair.find('=');

        if (equals != std::string_view::npos && pair.substr(0, equals) == name)
        {
            return percent_decode(pair.substr(equals + 1));
        }

        if (end == std::string_view::npos)
        {
            break;
        }

        rest.remove_prefix(end + 1);
    }

    return {};
}

namespace
{
    // Only a plain POST line reaches the bigger limit
    std::size_t size_limit(std::string_view data)
    {
        std::string_view path = data.substr(0, 5) == "POST " ? data.substr(5) : std::string_view();

        bool large = std::ranges::any_of(ansekai::http::kLargeRequestPaths, [path](std::string_view prefix) { return path.starts_with(prefix); });

        return large ? ansekai::http::kMaxLargeRequestSize : ansekai::http::kMaxRequestSize;
    }
} // namespace

/**
 * Read only the line and the headers
 */
ParseResult ansekai::http::parse_head(std::string_view data, Request &request, uint64_t &body_size)
{
    std::size_t header_end = data.find(kHeaderEnd);

    body_size = 0;

    // A head is small on every route, only the body of a few grows: the server parses the head again for each piece of a slow body
    if (header_end == std::string_view::npos)
    {
        return {data.size() > ansekai::http::kMaxRequestSize ? ParseStatus::TooLarge : ParseStatus::Incomplete, 0};
    }

    if (header_end + kHeaderEnd.size() > ansekai::http::kMaxRequestSize)
    {
        return {ParseStatus::TooLarge, 0};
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

    std::string_view length = request.header("Content-Length");

    if (!length.empty())
    {
        auto [end, error] = std::from_chars(length.data(), length.data() + length.size(), body_size);

        if (error == std::errc::result_out_of_range || (error == std::errc() && body_size > kMaxBodySize))
        {
            body_size = 0;
            return {ParseStatus::TooLarge, 0};
        }

        if (error != std::errc() || end != length.data() + length.size())
        {
            return {ParseStatus::Invalid, 0};
        }
    }

    return {ParseStatus::Done, header_end + kHeaderEnd.size()};
}

/**
 * Read the first request of the bytes
 */
ParseResult ansekai::http::parse_request(std::string_view data, Request &request)
{
    uint64_t body_size = 0;
    ParseResult head = parse_head(data, request, body_size);

    if (head.status != ParseStatus::Done)
    {
        return head;
    }

    std::size_t body_start = head.consumed;
    std::size_t limit = size_limit(data);

    if (body_size > limit - std::min(body_start, limit))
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
