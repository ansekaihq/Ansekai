#include "ansekai/http/request.hpp"

#include "check.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using ansekai::http::ParseStatus;
using ansekai::http::Request;

namespace
{
    // Every view of a request has to point inside the bytes it came from
    bool inside(std::string_view data, std::string_view part)
    {
        return part.empty() || (part.data() >= data.data() && part.data() + part.size() <= data.data() + data.size());
    }

    void check_views(std::string_view data, const Request &request)
    {
        FUZZ_CHECK(inside(data, request.method));
        FUZZ_CHECK(inside(data, request.path));
        FUZZ_CHECK(inside(data, request.query));
        FUZZ_CHECK(inside(data, request.body));

        for (const auto &[name, value] : request.headers)
        {
            FUZZ_CHECK(inside(data, name));
            FUZZ_CHECK(inside(data, value));
        }
    }

    // What the routes ask of a request, with names a client controls
    void use(const Request &request)
    {
        for (const auto &[name, value] : request.headers)
        {
            (void)request.header(name);
            (void)request.cookie(value);
        }

        for (std::string_view name : {"id", "gameId", "ticket", "a", ""})
        {
            (void)request.query_value(name);
            (void)request.cookie(name);
        }

        (void)request.header("Content-Length");
        (void)request.keep_alive();
    }
} // namespace

// The first bytes of a connection: the whole request, then only its head like a streaming route reads it
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *bytes, std::size_t size)
{
    // A copy of exactly the input, ASan sees a read past its end
    std::string copy(reinterpret_cast<const char *>(bytes), size);
    std::string_view data(copy);

    Request request;
    auto result = ansekai::http::parse_request(data, request);

    FUZZ_CHECK(result.consumed <= data.size());

    if (result.status == ParseStatus::Done)
    {
        FUZZ_CHECK(result.consumed > 0);
        check_views(data, request);
        use(request);
    }

    Request head;
    uint64_t body_size = 0;
    auto head_result = ansekai::http::parse_head(data, head, body_size);

    FUZZ_CHECK(head_result.consumed <= data.size());

    if (head_result.status == ParseStatus::Done)
    {
        check_views(data, head);
        use(head);

        // A whole request has the same head as the one read alone
        if (result.status == ParseStatus::Done)
        {
            FUZZ_CHECK(head.method == request.method && head.path == request.path && head.query == request.query);
            FUZZ_CHECK(head.headers.size() == request.headers.size());
            FUZZ_CHECK(head_result.consumed + request.body.size() == result.consumed);
        }
    }

    return 0;
}
