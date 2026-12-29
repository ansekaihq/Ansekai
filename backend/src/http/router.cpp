#include "ansekai/http/router.hpp"
#include "ansekai/db/database.hpp"

#include <exception>
#include <iostream>
#include <utility>

/**
 * Usings
 */
using Router = ansekai::http::Router;
using Route = ansekai::http::Route;
using RouteMode = ansekai::http::RouteMode;
using Handler = ansekai::http::Handler;
using Guarded = ansekai::http::Guarded;
using Request = ansekai::http::Request;
using Response = ansekai::http::Response;

/**
 * Add a route
 */
void Router::add(std::string_view method, std::string_view path, Handler handler, RouteMode mode)
{
    routes_.push_back({std::string(method), std::string(path), std::move(handler), mode});
}

/**
 * Add a route that streams its body or its answer
 */
void Router::add_stream(std::string_view method, std::string_view path, ansekai::http::StreamOpen open)
{
    routes_.push_back({std::string(method), std::string(path), {}, RouteMode::Stream, std::move(open)});
}

/**
 * Get the route of a request
 */
const Route *Router::find(const Request &request) const
{
    for (const Route &route : routes_)
    {
        if (route.path == request.path && route.method == request.method)
        {
            return &route;
        }
    }

    return nullptr;
}

/**
 * Every route that was added
 */
const std::vector<Route> &Router::routes() const
{
    return routes_;
}

/**
 * Run the handler of the request
 */
Response Router::handle(const Request &request) const
{
    Response response = answer(request);

    // Only the head may go out for this method, a proxy would take the bytes of a body for the start of the next answer
    if (request.method == "HEAD")
    {
        response.body.clear();
    }

    response.unheard = response.status == 503 && unheard(request);

    return response;
}

Response Router::answer(const Request &request) const
{
    // A bad handler or gate must not take the worker down with it
    try
    {
        if (auto stop = gate(request))
        {
            return *stop;
        }
    }
    catch (const std::exception &error)
    {
        auto *database = dynamic_cast<const ansekai::db::DatabaseError *>(&error);

        if (database != nullptr && database->passes())
        {
            return error_response(503, "database_unavailable");
        }

        std::cerr << request.method << " " << request.path << " failed at the gate: " << error.what() << std::endl;
        return error_response(500, "internal_error");
    }

    if (const Route *route = find(request))
    {
        try
        {
            return run(*route, request);
        }
        catch (const ansekai::http::Busy &)
        {
            return busy_response();
        }
        catch (const ansekai::http::AnswerLost &)
        {
            return error_response(504, "connection_lost");
        }
        catch (const ansekai::db::DatabaseError &error)
        {
            // PostgreSQL away, hung, full or too busy is no bug of the handler, the client may try again. A server that hears another error than this for
            // the writes of its rooms gives them up after a while
            if (error.passes())
            {
                if (!error.unavailable())
                {
                    std::cerr << request.method << " " << request.path << (error.too_slow() ? " took too long: " : " didn't go through this time: ") << error.what() << std::endl;
                }

                return error_response(503, "database_unavailable");
            }

            std::cerr << request.method << " " << request.path << " failed: " << error.what() << std::endl;
            return error_response(500, "internal_error");
        }
        catch (const std::exception &error)
        {
            std::cerr << request.method << " " << request.path << " failed: " << error.what() << std::endl;
            return error_response(500, "internal_error");
        }
    }

    for (const Route &route : routes_)
    {
        if (route.path == request.path)
        {
            return error_response(405, "method_not_allowed");
        }
    }

    return error_response(404, "not_found");
}

/**
 * Ask the guard, then the handler
 */
Response Router::run(const Route &route, const Request &request) const
{
    // What runs on the network thread can't wait for a guard that asks the database
    Guarded guarded = route.mode == RouteMode::Blocking ? guard(request) : Guarded{};

    if (guarded.stop)
    {
        return std::move(*guarded.stop);
    }

    auto forwarded = forward_ && route.mode == RouteMode::Blocking ? forward_(request) : std::nullopt;
    Response response = forwarded ? std::move(*forwarded) : route.handler(request);

    if (guarded.answered)
    {
        // The work is done, what the guard does with the answer can't undo it
        try
        {
            guarded.answered(response);
        }
        catch (const std::exception &error)
        {
            std::cerr << request.method << " " << request.path << " was answered, the guard failed after it: " << error.what() << std::endl;
        }
    }

    return response;
}

/**
 * Set what decides first whether a request is answered at all
 */
void Router::set_gate(std::function<std::optional<Response>(const Request &)> gate)
{
    gate_ = std::move(gate);
}

/**
 * Set what looks at a request before its handler does
 */
void Router::set_guard(std::function<Guarded(const Request &)> guard)
{
    guard_ = std::move(guard);
}

/**
 * Ask the guard
 */
Guarded Router::guard(const Request &request) const
{
    return guard_ ? guard_(request) : Guarded{};
}

/**
 * Set what may answer a blocking route in place of its handler
 */
void Router::set_forward(std::function<std::optional<Response>(const Request &)> forward)
{
    forward_ = std::move(forward);
}

/**
 * Set whose requests get no answer in place of a 503
 */
void Router::set_unheard(std::function<bool(const Request &)> unheard)
{
    unheard_ = std::move(unheard);
}

/**
 * Is it a request of a client like that
 */
bool Router::unheard(const Request &request) const
{
    return unheard_ && unheard_(request);
}

/**
 * Ask the gate
 */
std::optional<Response> Router::gate(const Request &request) const
{
    return gate_ ? gate_(request) : std::nullopt;
}
