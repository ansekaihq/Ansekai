#include "anteiku/http/router.hpp"

#include <exception>
#include <utility>

/**
 * Usings
 */
using Router = anteiku::http::Router;
using Handler = anteiku::http::Handler;
using Request = anteiku::http::Request;
using Response = anteiku::http::Response;

/**
 * Add a route
 */
void Router::add(std::string_view method, std::string_view path, Handler handler)
{
    routes_.push_back({std::string(method), std::string(path), std::move(handler)});
}

/**
 * Run the handler of the request
 */
Response Router::handle(const Request &request) const
{
    bool path_found = false;

    for (const Route &route : routes_)
    {
        if (route.path != request.path)
        {
            continue;
        }

        path_found = true;

        if (route.method != request.method)
        {
            continue;
        }

        // A bad handler must not take the worker down with it
        try
        {
            return route.handler(request);
        }
        catch (const std::exception &)
        {
            return {.status = 500, .body = R"({"error":"internal server error"})"};
        }
    }

    if (path_found)
    {
        return {.status = 405, .body = R"({"error":"method not allowed"})"};
    }

    return {.status = 404, .body = R"({"error":"not found"})"};
}
