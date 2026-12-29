#include "ansekai/http/router.hpp"
#include "ansekai/site/critical.hpp"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::site::critical::in_quotes;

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
    // What the start of a server with this one route says, the routes of a whole server are in the tests of admin_gate
    std::string problem_of(const char *method, const char *path, RouteMode mode)
    {
        Router router;

        if (mode == RouteMode::Stream)
        {
            router.add_stream(method, path, [](const Request &, uint64_t, ansekai::http::StreamContext) { return std::unexpected(Response{}); });
        }
        else
        {
            router.add(method, path, [](const Request &) { return Response{}; }, mode);
        }

        try
        {
            ansekai::site::critical::check_routes(router);
        }
        catch (const std::runtime_error &error)
        {
            return error.what();
        }

        return "";
    }

    void refuses_routes_nobody_decided_about()
    {
        ANSEKAI_CHECK(problem_of("POST", "/api/admin/something-new", RouteMode::Blocking).starts_with("POST /api/admin/something-new changes something"));
        ANSEKAI_CHECK(problem_of("POST", "/api/admin/something-new", RouteMode::Stream).starts_with("POST /api/admin/something-new changes something"));
        ANSEKAI_CHECK(problem_of("DELETE", "/api/admin/docs/delete", RouteMode::Blocking).starts_with("DELETE /api/admin/docs/delete changes something"));

        // The guard only runs where it may wait, and it sees no body of a stream
        ANSEKAI_CHECK(problem_of("POST", "/api/admin/docs/delete", RouteMode::Inline).contains("runs on the network thread"));
        ANSEKAI_CHECK(problem_of("POST", "/api/admin/docs/delete", RouteMode::Stream).contains("streams its body"));

        // A route its own module has to find words for
        ANSEKAI_CHECK(problem_of("POST", "/api/admin/plans/delete", RouteMode::Blocking).contains("has no words"));
        ansekai::site::critical::describe("/api/admin/plans/delete", [](ansekai::db::Database &, const nlohmann::json &, bool) { return std::vector<std::string>{"Delete the plan"}; });
        ANSEKAI_CHECK(!problem_of("POST", "/api/admin/plans/delete", RouteMode::Blocking).contains("/api/admin/plans/delete"));

        // Reading and the rest of the site are none of its business, a route of the table that is gone is
        ANSEKAI_CHECK(problem_of("GET", "/api/admin/something-new", RouteMode::Blocking).starts_with("the table of src/site/critical.cpp has /api/admin/"));
        ANSEKAI_CHECK(problem_of("POST", "/api/games", RouteMode::Blocking).ends_with("but no route has it"));
    }

    void quotes_a_text_of_a_request()
    {
        ANSEKAI_CHECK(in_quotes("Moonfall") == "\"Moonfall\"" && in_quotes("") == "\"\"" && in_quotes("Köln'de İş") == "\"Köln'de İş\"");
        ANSEKAI_CHECK(in_quotes("a\r\nCode: \"x\"\t\x7f") == "\"a  Code: 'x'  \"");

        // Marks that turn a text around, letters nobody sees and other ends of a line
        ANSEKAI_CHECK(in_quotes("a\u202eb\u200bc\u2028d\u2066e\ufefff\u0085g") == "\"a b c d e f g\"");
        ANSEKAI_CHECK(in_quotes("a\u2013b\u00a0\u2030") == "\"a\u2013b\u00a0\u2030\"");

        // 200 letters and not 200 bytes, never half a letter
        std::string letters;

        for (int index = 0; index < 200; index++)
        {
            letters += "ğ";
        }

        ANSEKAI_CHECK(in_quotes(letters) == "\"" + letters + "\"" && in_quotes(letters + "ğ") == "\"" + letters + "…\"");
        ANSEKAI_CHECK(in_quotes("\xe2\x80") == "\"\xe2\x80\"");
    }
} // namespace

int main()
{
    refuses_routes_nobody_decided_about();
    quotes_a_text_of_a_request();

    std::puts("ok");
}
