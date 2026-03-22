#include "anteiku/http/server.hpp"

#include "kagune/kagune.hpp"

#include <sys/socket.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include <optional>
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
using RouteMode = anteiku::http::RouteMode;
using Request = anteiku::http::Request;
using Response = anteiku::http::Response;
using ParseStatus = anteiku::http::ParseStatus;
using ThreadPool = anteiku::core::ThreadPool;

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
constexpr std::size_t kMaxPending = 2 * anteiku::http::kMaxRequestSize; // Bytes that wait while a request runs

namespace
{
    // A connection and the bytes that wait for the rest of their request
    struct Connection
    {
        Stream stream;
        std::string peer;
        std::unique_ptr<anteiku::tls::Session> tls = nullptr; // Empty on the plain port
        std::string pending = {};
        bool closing = false; // The last response is going out, more bytes mean nothing
        bool busy = false;    // A blocking request runs, responses must keep the order of requests
    };

    // Everything of a network thread, ids are never reused so a late answer can't reach a new connection
    struct Worker
    {
        kagune::Loop &loop;
        const Router &router;
        ThreadPool &blocking;
        std::unordered_map<uint64_t, Connection> connections;
        uint64_t next_id = 0;
    };

    void serve(Worker &worker, uint64_t id);

    // Send bytes as they are, false means that the connection is gone
    bool send_raw(Worker &worker, uint64_t id, std::string_view first, std::string_view second = {})
    {
        if (first.empty() && second.empty())
        {
            return true;
        }

        auto buffer = worker.loop.allocate(first.size() + second.size());

        // Peers are too slow and the memory is full, this one has to go
        if (!buffer)
        {
            worker.connections.erase(id);
            return false;
        }

        buffer->append(first);
        buffer->append(second);

        worker.connections.at(id).stream.write(std::move(*buffer));

        return true;
    }

    // Send the response and close the connection if it is the last one
    void respond(Worker &worker, uint64_t id, const Response &response, bool keep_alive)
    {
        Connection &connection = worker.connections.at(id);
        std::string head = anteiku::http::response_head(response, keep_alive);

        if (connection.tls)
        {
            if (!connection.tls->write(head) || !connection.tls->write(response.body))
            {
                worker.connections.erase(id);
                return;
            }

            if (!keep_alive)
            {
                connection.tls->close();
            }

            if (!send_raw(worker, id, connection.tls->output()))
            {
                return;
            }
        }
        else if (!send_raw(worker, id, head, response.body))
        {
            return;
        }

        if (keep_alive)
        {
            return;
        }

        connection.closing = true;
        connection.stream.shutdown([&worker, id](WriteResult)
        {
            worker.connections.erase(id);
        });
    }

    // Run a request on the thread pool, the answer comes back to the thread of the loop
    void run_blocking(Worker &worker, uint64_t id, std::string_view bytes)
    {
        Connection &connection = worker.connections.at(id);

        // Pending bytes change while the job runs, so it has its own copy
        auto copy = std::make_shared<std::string>(bytes);

        bool secure = connection.tls != nullptr;

        connection.busy = true;

        bool accepted = worker.blocking.submit([&worker, id, copy, secure, peer = connection.peer]
        {
            Request request;
            anteiku::http::parse_request(*copy, request);
            request.secure = secure;
            request.peer = peer;

            auto response = std::make_shared<Response>(worker.router.handle(request));
            bool keep_alive = request.keep_alive();

            worker.loop.post([&worker, id, response, keep_alive]
            {
                // The client left while the job ran
                auto connection = worker.connections.find(id);
                if (connection == worker.connections.end())
                {
                    return;
                }

                connection->second.busy = false;
                respond(worker, id, *response, keep_alive);

                if (keep_alive && worker.connections.contains(id))
                {
                    serve(worker, id);
                }
            });
        });

        if (!accepted)
        {
            connection.busy = false;
            respond(worker, id, anteiku::http::error_response(503, "busy"), false);
        }
    }

    // Answer the whole requests in the pending bytes, a blocking one stops the line until it is done
    void serve(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);
        std::size_t done = 0;

        while (done < connection.pending.size() && !connection.busy)
        {
            std::string_view data = std::string_view(connection.pending).substr(done);

            Request request;
            auto result = anteiku::http::parse_request(data, request);

            if (result.status == ParseStatus::Incomplete)
            {
                break;
            }

            if (result.status != ParseStatus::Done)
            {
                int status = result.status == ParseStatus::TooLarge ? 431 : result.status == ParseStatus::Unsupported ? 501 : 400;

                // The rest of the bytes can't be trusted after this
                respond(worker, id, anteiku::http::error_response(status, "bad_request"), false);
                return;
            }

            const auto *route = worker.router.find(request);

            if (route != nullptr && route->mode == RouteMode::Blocking)
            {
                run_blocking(worker, id, data.substr(0, result.consumed));

                if (!worker.connections.contains(id) || connection.closing)
                {
                    return;
                }

                done += result.consumed;
                break;
            }

            bool keep_alive = request.keep_alive();

            request.secure = connection.tls != nullptr;
            request.peer = connection.peer;

            respond(worker, id, worker.router.handle(request), keep_alive);

            // Slow peers can cost the connection in respond()
            if (!keep_alive || !worker.connections.contains(id))
            {
                return;
            }

            done += result.consumed;
        }

        connection.pending.erase(0, done);
    }
} // namespace

/**
 * Get the address of the other side of a socket
 */
std::string anteiku::http::peer_address(int fd)
{
    sockaddr_storage address{};
    socklen_t size = sizeof(address);

    if (getpeername(fd, reinterpret_cast<sockaddr *>(&address), &size) != 0)
    {
        return "";
    }

    return kagune::net::Address(reinterpret_cast<const sockaddr *>(&address), size).ip();
}

Server::Server(ServerOptions options)
    : options_(std::move(options)), blocking_(options_.blocking_threads, options_.blocking_queue)
{
    if (!options_.tls_certificate.empty())
    {
        tls_ = std::make_unique<anteiku::tls::Context>(options_.tls_certificate, options_.tls_key);
    }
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

    Worker worker{loop, router_, blocking_, {}};

    auto accept = [&worker](AcceptResult accepted, const anteiku::tls::Context *tls)
    {
        if (!accepted)
        {
            std::cerr << "accept failed: " << accepted.error().message() << std::endl;
            return;
        }

        uint64_t id = worker.next_id++;
        std::string peer = anteiku::http::peer_address(accepted->fd());
        auto &connection = worker.connections.emplace(id, Connection{std::move(*accepted), std::move(peer)}).first->second;

        if (tls != nullptr)
        {
            connection.tls = std::make_unique<anteiku::tls::Session>(*tls);
        }

        connection.stream.on_recv([&worker, id](RecvResult data)
        {
            // Connection is closed or failed
            if (!data || data->empty())
            {
                worker.connections.erase(id);
                return;
            }

            auto &connection = worker.connections.at(id);

            if (connection.closing)
            {
                return;
            }

            if (connection.tls)
            {
                bool valid = connection.tls->feed(data->data(), connection.pending);

                // The handshake answers without any request
                if (!send_raw(worker, id, connection.tls->output()))
                {
                    return;
                }

                if (!valid)
                {
                    worker.connections.erase(id);
                    return;
                }
            }
            else
            {
                connection.pending += data->data();
            }

            if (connection.pending.size() > kMaxPending)
            {
                worker.connections.erase(id);
                return;
            }

            if (!connection.busy)
            {
                serve(worker, id);
            }
        });
    };

    auto listener = Listener::listen(loop, options_.address, options_.port, {.port_mode = kagune::PortMode::Shared});

    listener.on_accept([&accept](AcceptResult accepted) { accept(std::move(accepted), nullptr); });

    std::optional<Listener> secure_listener;

    if (tls_)
    {
        secure_listener = Listener::listen(loop, options_.tls_address, options_.tls_port, {.port_mode = kagune::PortMode::Shared});
        secure_listener->on_accept([&accept, this](AcceptResult accepted) { accept(std::move(accepted), tls_.get()); });
    }

    loop.run();
}
