#include "ansekai/core/json.hpp"
#include "ansekai/http/request.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/http/router.hpp"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

using ansekai::http::ParseStatus;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::Router;
using ansekai::http::parse_request;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    ParseStatus status_of(std::string_view data)
    {
        Request request;
        return parse_request(data, request).status;
    }

    // A size that no signed number or no disk holds never reaches a route
    void refuses_a_huge_body()
    {
        for (const char *length : {"18446744073709551615", "18446744073709551616", "9223372036854775808", "9223372036854775807", "281474976710657"})
        {
            Request request;
            uint64_t size = 0;
            std::string data = std::string("POST /upload HTTP/1.1\r\nContent-Length: ") + length + "\r\n\r\n";

            ANSEKAI_CHECK(ansekai::http::parse_head(data, request, size).status == ParseStatus::TooLarge && size == 0);
        }

        Request request;
        uint64_t size = 0;

        ANSEKAI_CHECK(ansekai::http::parse_head("POST /upload HTTP/1.1\r\nContent-Length: 281474976710656\r\n\r\n", request, size).status == ParseStatus::Done);
        ANSEKAI_CHECK(size == ansekai::http::kMaxBodySize);
    }

    void reads_json_of_a_depth()
    {
        auto nested = [](int depth) { return std::string(static_cast<std::size_t>(depth), '[') + std::string(static_cast<std::size_t>(depth), ']'); };

        ANSEKAI_CHECK(!ansekai::core::parse_json(nested(ansekai::core::kMaxJsonDepth)).is_discarded());
        ANSEKAI_CHECK(ansekai::core::parse_json(nested(ansekai::core::kMaxJsonDepth + 1)).is_discarded());
        ANSEKAI_CHECK(ansekai::core::parse_json(nested(300000)).is_discarded());
        ANSEKAI_CHECK(ansekai::core::parse_json("{\"a\":" + nested(ansekai::core::kMaxJsonDepth) + "}").is_discarded());

        // Brackets in a text are letters, whatever stands before them
        ANSEKAI_CHECK(ansekai::core::parse_json("\"" + nested(500) + "\"").is_string());
        ANSEKAI_CHECK(ansekai::core::parse_json("[\"\\\"" + nested(500) + "\"]").is_array());
        ANSEKAI_CHECK(ansekai::core::parse_json("[\"\\\\\", " + nested(500) + "]").is_discarded());

        // One after the other isn't deep
        std::string wide = "[";

        for (int index = 0; index < 500; index++)
        {
            wide += "[],";
        }

        ANSEKAI_CHECK(ansekai::core::parse_json(wide + "[]]").size() == 501);
        ANSEKAI_CHECK(ansekai::core::stored_json("1e999").is_null() && ansekai::core::stored_json("5") == 5);
    }

    void answers_a_head_without_a_body()
    {
        Router router;

        router.add("GET", "/there", [](const Request &) { return Response{.body = "{}"}; });

        for (const char *path : {"/there", "/nowhere"})
        {
            std::string data = std::string("HEAD ") + path + " HTTP/1.1\r\n\r\n";
            Request request;

            ANSEKAI_CHECK(parse_request(data, request).status == ParseStatus::Done);

            Response response = router.handle(request);

            ANSEKAI_CHECK(response.status >= 400 && response.body.empty());
            ANSEKAI_CHECK(ansekai::http::response_head(response, true).contains("Content-Length: 0"));
        }
    }

    void parses_a_whole_request()
    {
        std::string data = "GET /api/hello?a=1 HTTP/1.1\r\nHost: x\r\nX-Name:  value \r\n\r\n";
        Request request;
        auto result = parse_request(data, request);

        ANSEKAI_CHECK(result.status == ParseStatus::Done);
        ANSEKAI_CHECK(result.consumed == data.size());
        ANSEKAI_CHECK(request.method == "GET");
        ANSEKAI_CHECK(request.path == "/api/hello");
        ANSEKAI_CHECK(request.query == "a=1");
        ANSEKAI_CHECK(request.header("host") == "x");
        ANSEKAI_CHECK(request.header("X-NAME") == "value");
        ANSEKAI_CHECK(request.header("Missing").empty());
        ANSEKAI_CHECK(request.keep_alive());
    }

    void reads_the_body()
    {
        std::string data = "POST /x HTTP/1.1\r\nContent-Length: 5\r\n\r\nhelloGET";
        Request request;
        auto result = parse_request(data, request);

        ANSEKAI_CHECK(result.status == ParseStatus::Done);
        ANSEKAI_CHECK(request.body == "hello");
        ANSEKAI_CHECK(result.consumed == data.size() - 3);
    }

    void waits_for_more_bytes()
    {
        ANSEKAI_CHECK(status_of("GET / HT") == ParseStatus::Incomplete);
        ANSEKAI_CHECK(status_of("POST /x HTTP/1.1\r\nContent-Length: 5\r\n\r\nhe") == ParseStatus::Incomplete);
    }

    void refuses_bad_requests()
    {
        ANSEKAI_CHECK(status_of("NOT HTTP\r\n\r\n") == ParseStatus::Invalid);
        ANSEKAI_CHECK(status_of("GET nopath HTTP/1.1\r\n\r\n") == ParseStatus::Invalid);
        ANSEKAI_CHECK(status_of("GET / HTTP/1.1\r\nno colon\r\n\r\n") == ParseStatus::Invalid);
        ANSEKAI_CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: abc\r\n\r\n") == ParseStatus::Invalid);
        ANSEKAI_CHECK(status_of("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n") == ParseStatus::Unsupported);
    }

    void refuses_big_requests()
    {
        ANSEKAI_CHECK(status_of(std::string(ansekai::http::kMaxRequestSize + 1, 'x')) == ParseStatus::TooLarge);
        ANSEKAI_CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n") == ParseStatus::TooLarge);
        ANSEKAI_CHECK(status_of("POST / HTTP/1.1\r\nContent-Length: 18446744073709551615\r\n\r\n") == ParseStatus::TooLarge);

        // A route of code takes a big body, its head is as small as any other: each piece of a slow body would parse it again
        std::string big_head = "POST /api/game/plugins/save HTTP/1.1\r\nX-Fill: " + std::string(ansekai::http::kMaxRequestSize, 'x');

        ANSEKAI_CHECK(status_of(big_head) == ParseStatus::TooLarge);
        ANSEKAI_CHECK(status_of(big_head + "\r\nContent-Length: 2\r\n\r\nhi") == ParseStatus::TooLarge);
        ANSEKAI_CHECK(status_of("POST /api/game/plugins/save HTTP/1.1\r\nContent-Length: 100000\r\n\r\n" + std::string(100000, 'x')) == ParseStatus::Done);
    }

    void reads_connection_close()
    {
        Request request;

        parse_request("GET / HTTP/1.1\r\nConnection: Close\r\n\r\n", request);

        ANSEKAI_CHECK(!request.keep_alive());
    }

    void router_finds_handlers_and_errors()
    {
        Router router;

        router.add("GET", "/ok", [](const Request &) { return Response{.body = "fine"}; });
        router.add("GET", "/bad", [](const Request &) -> Response { throw std::runtime_error("test"); });

        Request request;
        request.method = "GET";
        request.path = "/ok";
        ANSEKAI_CHECK(router.handle(request).body == "fine");

        request.method = "POST";
        ANSEKAI_CHECK(router.handle(request).status == 405);

        request.method = "GET";
        request.path = "/none";
        ANSEKAI_CHECK(router.handle(request).status == 404);

        request.path = "/bad";
        ANSEKAI_CHECK(router.handle(request).status == 500);
    }

    void router_asks_its_guard()
    {
        Router router;
        int ran = 0;
        int heard = 0;

        router.add("POST", "/slow", [&ran](const Request &) { return ran++, Response{.status = 201}; }, ansekai::http::RouteMode::Blocking);
        router.add("POST", "/quick", [&ran](const Request &) { return ran++, Response{}; });

        Request request;
        request.method = "POST";
        request.path = "/slow";
        ANSEKAI_CHECK(router.handle(request).status == 201 && router.routes().size() == 2);

        // It answers in place of the handler, only where waiting for it is allowed
        router.set_guard([](const Request &) { return ansekai::http::Guarded{.stop = ansekai::http::error_response(403, "no")}; });
        ANSEKAI_CHECK(router.handle(request).status == 403 && ran == 1);
        request.path = "/quick";
        ANSEKAI_CHECK(router.handle(request).status == 200 && ran == 2);

        // Or hears what the handler answered. What goes wrong with it there changes nothing for the client
        request.path = "/slow";
        router.set_guard([&heard](const Request &) { return ansekai::http::Guarded{.answered = [&heard](const Response &answer) { heard = answer.status; throw std::runtime_error("test"); }}; });
        ANSEKAI_CHECK(router.handle(request).status == 201 && ran == 3 && heard == 201);

        // One that can't decide lets nothing through
        router.set_guard([](const Request &) -> ansekai::http::Guarded { throw std::runtime_error("test"); });
        ANSEKAI_CHECK(router.handle(request).status == 500 && ran == 3);
    }

    void writes_the_head()
    {
        Response response{.body = "abc"};
        std::string head = ansekai::http::response_head(response, true);

        ANSEKAI_CHECK(head.starts_with("HTTP/1.1 200 OK\r\n"));
        ANSEKAI_CHECK(head.contains("Content-Length: 3\r\n"));
        ANSEKAI_CHECK(head.contains("Connection: keep-alive\r\n"));
        ANSEKAI_CHECK(head.ends_with("\r\n\r\n"));
    }
} // namespace

int main()
{
    refuses_a_huge_body();
    reads_json_of_a_depth();
    answers_a_head_without_a_body();
    parses_a_whole_request();
    reads_the_body();
    waits_for_more_bytes();
    refuses_bad_requests();
    refuses_big_requests();
    reads_connection_close();
    router_finds_handlers_and_errors();
    router_asks_its_guard();
    writes_the_head();

    std::puts("ok");
}
