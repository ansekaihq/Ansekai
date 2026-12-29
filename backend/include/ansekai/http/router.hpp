#pragma once

#include "ansekai/http/request.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/http/stream.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ansekai::http
{
    using Handler = std::function<Response(const Request &)>;

    enum class RouteMode
    {
        Inline,  // Runs on the network thread, it must never wait for anything
        Blocking, // Runs on the thread pool, it can use the database or hash a password
        Stream    // Opens on the thread pool, then its body and answer move in pieces on the network thread
    };

    struct Route
    {
        std::string method;
        std::string path;
        Handler handler;
        RouteMode mode;
        StreamOpen open = {}; // Only a streaming route has it
    };

    // What a guard makes of a request before its handler runs
    struct Guarded
    {
        std::optional<Response> stop = std::nullopt;             // The answer in place of the handler
        std::function<void(const Response &)> answered = nullptr; // Hears what the handler answered, a streaming route has no answer to hear of yet
    };

    // Finds the handler of a request, routes are added before the server starts and only read after it
    class Router
    {
    public:
        // Add a route
        void add(std::string_view method, std::string_view path, Handler handler, RouteMode mode = RouteMode::Inline);

        // Add a route that streams its body or its answer
        void add_stream(std::string_view method, std::string_view path, StreamOpen open);

        // Get the route of a request
        const Route *find(const Request &request) const;

        // Every route that was added
        const std::vector<Route> &routes() const;

        // Run the handler of the request, or make the error response; the answer to a HEAD has no body
        Response handle(const Request &request) const;

        // Set what decides first whether a request is answered at all, it must not block
        void set_gate(std::function<std::optional<Response>(const Request &)> gate);

        // Ask the gate, empty means that the request can go on
        std::optional<Response> gate(const Request &request) const;

        // Set what looks at a request before its handler does, for blocking and streaming routes. It runs on the thread pool, of a streaming route it sees
        // only the head
        void set_guard(std::function<Guarded(const Request &)> guard);

        // Ask the guard
        Guarded guard(const Request &request) const;

        // Set what may answer a blocking route in place of its handler, the main sends requests of games on other servers there
        void set_forward(std::function<std::optional<Response>(const Request &)> forward);

        // Set whose requests get no answer when the server has no room for them now: a client that takes a 503 for the end of what it sent
        // sends it again when it hears nothing. It must not block
        void set_unheard(std::function<bool(const Request &)> unheard);

        // Is it the request of such a client
        bool unheard(const Request &request) const;

    private:
        Response answer(const Request &request) const;
        Response run(const Route &route, const Request &request) const;

        std::vector<Route> routes_;
        std::function<std::optional<Response>(const Request &)> gate_ = nullptr;
        std::function<Guarded(const Request &)> guard_ = nullptr;
        std::function<std::optional<Response>(const Request &)> forward_ = nullptr;
        std::function<bool(const Request &)> unheard_ = nullptr;
    };
} // namespace ansekai::http
