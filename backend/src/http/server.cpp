#include "anteiku/http/server.hpp"

#include "anteiku/http/websocket.hpp"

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
using Sockets = anteiku::http::Sockets;
using Frame = anteiku::http::Frame;
using FrameStatus = anteiku::http::FrameStatus;
using Opcode = anteiku::http::Opcode;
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
constexpr std::size_t kMaxPending = 2 * anteiku::http::kMaxLargeRequestSize; // Bytes that wait while a request runs
constexpr std::string_view kSocketPath = "/api/socket";
constexpr std::string_view kSocketVersion = "13";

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
        std::string game_id = {}; // Filled in when this became a WebSocket
        std::string message = {}; // Frames of a message that isn't whole yet
        std::shared_ptr<anteiku::realtime::Channel> channel = nullptr; // Only a WebSocket has one
    };

    // Everything of a network thread, ids are never reused so a late answer can't reach a new connection
    struct Worker
    {
        kagune::Loop &loop;
        const Router &router;
        ThreadPool &blocking;
        const Sockets &sockets;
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

        // Kagune copies with memcpy, which must not get the empty view of a response without a body
        if (!first.empty())
        {
            buffer->append(first);
        }

        if (!second.empty())
        {
            buffer->append(second);
        }

        worker.connections.at(id).stream.write(std::move(*buffer));

        return true;
    }

    // Send bytes through TLS if the connection has it, false means that the connection is gone
    bool send_bytes(Worker &worker, uint64_t id, std::string_view bytes)
    {
        Connection &connection = worker.connections.at(id);

        if (!connection.tls)
        {
            return send_raw(worker, id, bytes);
        }

        if (!connection.tls->write(bytes))
        {
            worker.connections.erase(id);
            return false;
        }

        return send_raw(worker, id, connection.tls->output());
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

    // A peer that doesn't read has no place in the memory
    void send_socket(Worker &worker, uint64_t id, Opcode opcode, std::string_view text)
    {
        auto connection = worker.connections.find(id);

        if (connection == worker.connections.end())
        {
            return;
        }

        if (!connection->second.stream.writable())
        {
            worker.connections.erase(connection);
            return;
        }

        send_bytes(worker, id, anteiku::http::make_frame(opcode, text));
    }

    bool wants_socket(const Request &request)
    {
        return request.method == "GET" && request.path == kSocketPath && !request.header("Sec-WebSocket-Key").empty();
    }

    // The check needs the database, bytes that came after the upgrade wait for its answer
    void open_socket(Worker &worker, uint64_t id, std::string_view bytes)
    {
        Connection &connection = worker.connections.at(id);
        auto copy = std::make_shared<std::string>(bytes);

        connection.busy = true;

        bool accepted = worker.blocking.submit([&worker, id, copy, secure = connection.tls != nullptr, peer = connection.peer]
        {
            Request request;
            anteiku::http::parse_request(*copy, request);
            request.secure = secure;
            request.peer = peer;

            auto game_id = std::make_shared<std::string>();
            auto refused = std::make_shared<Response>(request.header("Sec-WebSocket-Version") == kSocketVersion ? worker.sockets.accept(request, *game_id) : anteiku::http::error_response(400, "bad_request"));
            auto answer = std::make_shared<std::string>(anteiku::http::socket_accept_key(request.header("Sec-WebSocket-Key")));

            worker.loop.post([&worker, id, game_id, refused, answer]
            {
                auto found = worker.connections.find(id);

                if (found == worker.connections.end())
                {
                    return;
                }

                Connection &connection = found->second;

                connection.busy = false;

                if (refused->status != 0)
                {
                    respond(worker, id, *refused, false);
                    return;
                }

                connection.game_id = *game_id;
                connection.channel = anteiku::realtime::hub().channel(*game_id, [&worker, id](const std::string &text)
                {
                    worker.loop.post([&worker, id, text] { send_socket(worker, id, Opcode::Text, text); });
                });

                if (send_bytes(worker, id, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + *answer + "\r\n\r\n"))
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

    // Run a message on the thread pool, messages of a client run one at a time
    void run_socket_message(Worker &worker, uint64_t id, std::string message)
    {
        Connection &connection = worker.connections.at(id);

        connection.busy = true;

        bool accepted = worker.blocking.submit([&worker, id, game_id = connection.game_id, peer = connection.peer, channel = connection.channel, message = std::move(message)]
        {
            auto answer = std::make_shared<std::string>(worker.sockets.message(game_id, peer, channel, message));

            worker.loop.post([&worker, id, answer]
            {
                auto connection = worker.connections.find(id);

                if (connection == worker.connections.end())
                {
                    return;
                }

                connection->second.busy = false;
                send_socket(worker, id, Opcode::Text, *answer);

                if (worker.connections.contains(id))
                {
                    serve(worker, id);
                }
            });
        });

        // The client sees a closed connection and comes back
        if (!accepted)
        {
            worker.connections.erase(id);
        }
    }

    void close_socket(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);

        if (!send_bytes(worker, id, anteiku::http::make_frame(Opcode::Close, "")))
        {
            return;
        }

        connection.closing = true;
        connection.stream.shutdown([&worker, id](WriteResult)
        {
            worker.connections.erase(id);
        });
    }

    // Take the frames in the pending bytes, a message stops the line until it is done
    void serve_socket(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);
        std::size_t done = 0;

        while (done < connection.pending.size() && !connection.busy)
        {
            Frame frame;
            FrameStatus status = anteiku::http::read_frame(std::string_view(connection.pending).substr(done), frame);

            if (status == FrameStatus::Incomplete)
            {
                break;
            }

            if (status == FrameStatus::Invalid)
            {
                worker.connections.erase(id);
                return;
            }

            done += frame.consumed;

            if (frame.opcode == Opcode::Close)
            {
                close_socket(worker, id);
                return;
            }

            if (frame.opcode == Opcode::Ping)
            {
                send_socket(worker, id, Opcode::Pong, frame.payload);

                if (!worker.connections.contains(id))
                {
                    return;
                }

                continue;
            }

            if (frame.opcode == Opcode::Pong)
            {
                continue;
            }

            // Only text and its continuation frames are left, a text frame can't start inside a message
            bool first = frame.opcode == Opcode::Text;

            if (frame.opcode == Opcode::Binary || first != connection.message.empty() || connection.message.size() + frame.payload.size() > anteiku::http::kMaxSocketMessage)
            {
                worker.connections.erase(id);
                return;
            }

            connection.message += frame.payload;

            if (frame.last)
            {
                run_socket_message(worker, id, std::exchange(connection.message, {}));

                if (!worker.connections.contains(id))
                {
                    return;
                }
            }
        }

        connection.pending.erase(0, done);
    }

    // Answer the whole requests in the pending bytes, a blocking one stops the line until it is done
    void serve(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);
        std::size_t done = 0;

        if (connection.channel)
        {
            serve_socket(worker, id);
            return;
        }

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

            if (worker.sockets.accept && wants_socket(request))
            {
                open_socket(worker, id, data.substr(0, result.consumed));

                if (!worker.connections.contains(id) || connection.closing)
                {
                    return;
                }

                done += result.consumed;
                break;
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
 * Set what serves WebSocket clients
 */
void Server::set_sockets(Sockets sockets)
{
    sockets_ = std::move(sockets);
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

    Worker worker{loop, router_, blocking_, sockets_, {}};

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
