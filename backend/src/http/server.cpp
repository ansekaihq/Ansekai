#include "anteiku/http/server.hpp"

#include "kagune/kagune.hpp"

#include <algorithm>
#include <iostream>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * Usings
 */
using Server = anteiku::http::Server;
using ServerOptions = anteiku::http::ServerOptions;
using Router = anteiku::http::Router;
using Request = anteiku::http::Request;
using Response = anteiku::http::Response;
using ParseStatus = anteiku::http::ParseStatus;

using kagune::net::tcp::AcceptResult;
using kagune::net::tcp::Listener;
using kagune::net::tcp::RecvResult;
using kagune::net::tcp::Stream;
using kagune::net::tcp::WriteResult;

/**
 * Constants
 */
constexpr unsigned kEntries = 256;
constexpr unsigned kMaxWorkers = 16;

namespace
{
    // A connection and the bytes that wait for the rest of their request
    struct Connection
    {
        Stream stream;
        std::string pending;
        bool closing = false; // The last response is going out, more bytes mean nothing
    };

    using Connections = std::unordered_map<int, Connection>;

    // Send the response and close the connection if it is the last one
    void respond(kagune::Loop &loop, Connections &connections, int fd, const Response &response, bool keep_alive)
    {
        Connection &connection = connections.at(fd);
        std::string head = anteiku::http::response_head(response, keep_alive);

        auto buffer = loop.allocate(head.size() + response.body.size());

        // Peers are too slow and the memory is full, this one has to go
        if (!buffer)
        {
            connections.erase(fd);
            return;
        }

        buffer->append(head);
        buffer->append(response.body);

        connection.stream.write(std::move(*buffer));

        if (keep_alive)
        {
            return;
        }

        connection.closing = true;
        connection.stream.shutdown([&connections, fd](WriteResult result)
        {
            // A cancelled write can arrive after the FD is reused
            if (result)
            {
                connections.erase(fd);
            }
        });
    }

    // Answer every whole request in the pending bytes
    void serve(kagune::Loop &loop, const Router &router, Connections &connections, int fd)
    {
        Connection &connection = connections.at(fd);
        std::string_view data = connection.pending;
        std::size_t done = 0;

        while (done < data.size())
        {
            Request request;
            auto result = anteiku::http::parse_request(data.substr(done), request);

            if (result.status == ParseStatus::Incomplete)
            {
                break;
            }

            if (result.status != ParseStatus::Done)
            {
                int status = result.status == ParseStatus::TooLarge ? 431 : result.status == ParseStatus::Unsupported ? 501 : 400;

                // The rest of the bytes can't be trusted after this
                respond(loop, connections, fd, {.status = status, .body = R"({"error":"bad request"})"}, false);
                return;
            }

            bool keep_alive = request.keep_alive();

            respond(loop, connections, fd, router.handle(request), keep_alive);

            if (!keep_alive)
            {
                return;
            }

            // Slow peers can cost the connection in respond()
            if (!connections.contains(fd))
            {
                return;
            }

            done += result.consumed;
        }

        connection.pending.erase(0, done);
    }
} // namespace

Server::Server(ServerOptions options) : options_(std::move(options))
{
}

/**
 * Get the routes
 */
Router &Server::router()
{
    return router_;
}

/**
 * Serve until the process ends
 */
void Server::run()
{
    unsigned count = options_.workers;

    if (count == 0)
    {
        count = std::clamp(std::thread::hardware_concurrency() / 2, 1u, kMaxWorkers);
    }

    std::vector<std::jthread> workers;

    for (unsigned index = 0; index < count; index++)
    {
        workers.emplace_back([this]
        {
            try
            {
                work();
            }
            catch (const std::system_error &error)
            {
                std::cerr << "worker failed: " << error.what() << std::endl;
            }
        });
    }
}

/**
 * Serve on the current thread
 */
void Server::work()
{
    kagune::Loop loop({.entries = kEntries});

    auto listener = Listener::listen(loop, options_.address, options_.port, {.port_mode = kagune::PortMode::Shared});

    Connections connections;

    listener.on_accept([&](AcceptResult accepted)
    {
        if (!accepted)
        {
            std::cerr << "accept failed: " << accepted.error().message() << std::endl;
            return;
        }

        int fd = accepted->fd();
        auto &connection = connections.emplace(fd, Connection{std::move(*accepted), {}, false}).first->second;

        connection.stream.on_recv([&, fd](RecvResult data)
        {
            // Connection is closed or failed
            if (!data || data->empty())
            {
                connections.erase(fd);
                return;
            }

            auto &connection = connections.at(fd);

            if (connection.closing)
            {
                return;
            }

            connection.pending += data->data();

            serve(loop, router_, connections, fd);
        });
    });

    loop.run();
}
