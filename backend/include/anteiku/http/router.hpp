#pragma once

#include "anteiku/http/request.hpp"
#include "anteiku/http/response.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace anteiku::http
{
    using Handler = std::function<Response(const Request &)>;

    enum class RouteMode
    {
        Inline,  // Runs on the network thread, it must never wait for anything
        Blocking // Runs on the thread pool, it can use the database or hash a password
    };

    struct Route
    {
        std::string method;
        std::string path;
        Handler handler;
        RouteMode mode;
    };

    // Finds the handler of a request, routes are added before the server starts and only read after it
    class Router
    {
    public:
        // Add a route
        void add(std::string_view method, std::string_view path, Handler handler, RouteMode mode = RouteMode::Inline);

        // Get the route of a request
        const Route *find(const Request &request) const;

        // Run the handler of the request, or make the error response
        Response handle(const Request &request) const;

    private:
        std::vector<Route> routes_;
    };
} // namespace anteiku::http
