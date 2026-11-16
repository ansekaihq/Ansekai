#include "ansekai/http/server.hpp"

#include "ansekai/http/websocket.hpp"

#include "tsunagi/tsunagi.hpp"

#include <sys/socket.h>

#include <algorithm>
#include <expected>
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
using Server = ansekai::http::Server;
using ServerOptions = ansekai::http::ServerOptions;
using Router = ansekai::http::Router;
using RouteMode = ansekai::http::RouteMode;
using Request = ansekai::http::Request;
using Response = ansekai::http::Response;
using ParseStatus = ansekai::http::ParseStatus;
using Sockets = ansekai::http::Sockets;
using Exchange = ansekai::http::Exchange;
using Frame = ansekai::http::Frame;
using FrameStatus = ansekai::http::FrameStatus;
using Opcode = ansekai::http::Opcode;
using ThreadPool = ansekai::core::ThreadPool;

using tsunagi::net::tcp::AcceptResult;
using tsunagi::net::tcp::Listener;
using tsunagi::net::tcp::RecvResult;
using tsunagi::net::tcp::Stream;
using tsunagi::net::tcp::WriteResult;

/**
 * Constants
 */
constexpr unsigned kEntries = 256;
constexpr unsigned kMaxWorkers = 16;
constexpr std::size_t kMaxPending = 2 * ansekai::http::kMaxLargeRequestSize; // Bytes that wait while a request runs
constexpr std::size_t kMaxStreamPending = 16 * 1024 * 1024; // Body bytes that wait for the disk, a faster client loses the connection
constexpr std::size_t kStreamPiece = 1024 * 1024;            // Most bytes that go to an exchange at once
constexpr std::size_t kStreamHighWater = 1024 * 1024;        // An answer waits for the peer above this
constexpr std::size_t kStreamLowWater = 256 * 1024;
constexpr uint64_t kMaxDiscard = 256 * 1024 * 1024; // A refused body is read to the end up to this, proxies break on a connection that closes under them
constexpr std::string_view kSocketPath = "/api/socket";
constexpr std::string_view kSocketVersion = "13";
constexpr std::chrono::seconds kSocketSweep(2);

namespace
{
    // A connection and the bytes that wait for the rest of their request
    struct Connection
    {
        Stream stream;
        std::string peer;
        std::unique_ptr<ansekai::tls::Session> tls = nullptr; // Empty on the plain port
        std::string pending = {};
        bool closing = false; // The last response is going out, more bytes mean nothing
        bool busy = false;    // A blocking request runs, responses must keep the order of requests
        std::string game_id = {}; // Filled in when this became a WebSocket
        std::string message = {}; // Frames of a message that isn't whole yet
        bool binary = false;      // The message came in binary frames
        std::shared_ptr<ansekai::realtime::Channel> channel = nullptr; // Only a WebSocket has one
        std::shared_ptr<Exchange> exchange = nullptr; // A streaming request runs
        uint64_t body_left = 0;    // Bytes of its body that didn't go to it yet
        uint64_t answer_left = 0;  // Bytes of its answer that didn't go out yet
        bool feeding = false;      // A call of the exchange didn't answer yet
        bool answering = false;    // The head of its answer went out
        bool stream_keep_alive = false;
        bool draining = false;     // A refused body is thrown away, the connection closes after it
    };

    // Everything of a network thread, ids are never reused so a late answer can't reach a new connection
    struct Worker
    {
        tsunagi::Loop &loop;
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

        // Tsunagi copies with memcpy, which must not get the empty view of a response without a body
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
        std::string head = ansekai::http::response_head(response, keep_alive);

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
            ansekai::http::parse_request(*copy, request);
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
            respond(worker, id, ansekai::http::error_response(503, "busy"), false);
        }
    }

    // Close after the last bytes, or go on with the next request
    void end_stream(Worker &worker, uint64_t id, bool keep_alive)
    {
        Connection &connection = worker.connections.at(id);

        connection.exchange.reset();
        connection.busy = false;
        connection.feeding = false;
        connection.answering = false;

        if (!keep_alive)
        {
            if (connection.tls)
            {
                connection.tls->close();

                if (!send_raw(worker, id, connection.tls->output()))
                {
                    return;
                }
            }

            connection.closing = true;
            connection.stream.shutdown([&worker, id](WriteResult)
            {
                worker.connections.erase(id);
            });

            return;
        }

        serve(worker, id);
    }

    // Throw away the bytes of a refused body, then close
    void drain_body(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);
        std::size_t take = static_cast<std::size_t>(std::min<uint64_t>(connection.pending.size(), connection.body_left));

        connection.pending.erase(0, take);
        connection.body_left -= take;

        if (connection.body_left == 0)
        {
            connection.draining = false;
            end_stream(worker, id, false);
        }
    }

    // Send the answer of an exchange in pieces, it waits whenever the peer reads slower
    void pull_answer(Worker &worker, uint64_t id)
    {
        auto found = worker.connections.find(id);

        if (found == worker.connections.end() || !found->second.answering || found->second.feeding)
        {
            return;
        }

        Connection &connection = found->second;

        if (connection.answer_left == 0)
        {
            end_stream(worker, id, connection.stream_keep_alive);
            return;
        }

        if (!connection.stream.writable())
        {
            return;
        }

        connection.feeding = true;
        connection.exchange->read([&worker, id](std::string_view piece)
        {
            auto found = worker.connections.find(id);

            if (found == worker.connections.end())
            {
                return;
            }

            Connection &connection = found->second;

            // The length went out in the head, a shorter answer can only end with the connection
            if (piece.empty() || piece.size() > connection.answer_left)
            {
                worker.connections.erase(id);
                return;
            }

            connection.feeding = false;
            connection.answer_left -= piece.size();

            if (!send_bytes(worker, id, piece))
            {
                return;
            }

            // A piece from memory can answer at once, the next one waits for the loop so the stack doesn't grow
            worker.loop.next_tick([&worker, id] { pull_answer(worker, id); });
        });
    }

    void send_answer(Worker &worker, uint64_t id, Response response)
    {
        Connection &connection = worker.connections.at(id);
        bool keep_alive = connection.stream_keep_alive && connection.body_left == 0;

        if (!response.length)
        {
            connection.exchange.reset();
            connection.busy = false;
            connection.feeding = false;
            respond(worker, id, response, keep_alive);

            if (keep_alive && worker.connections.contains(id))
            {
                serve(worker, id);
            }

            return;
        }

        connection.stream_keep_alive = keep_alive;
        connection.answer_left = *response.length;
        connection.answering = true;

        if (!send_bytes(worker, id, ansekai::http::response_head(response, keep_alive)))
        {
            return;
        }

        pull_answer(worker, id);
    }

    // Give the waiting body bytes to the exchange, then ask for its answer
    void pump_stream(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);

        if (!connection.exchange || connection.feeding || connection.answering)
        {
            return;
        }

        if (connection.body_left > 0)
        {
            if (connection.pending.empty())
            {
                return;
            }

            std::size_t take = static_cast<std::size_t>(std::min<uint64_t>({connection.pending.size(), connection.body_left, kStreamPiece}));
            std::string piece = connection.pending.substr(0, take);

            connection.pending.erase(0, take);
            connection.body_left -= take;
            connection.feeding = true;

            connection.exchange->write(std::move(piece), [&worker, id](bool more)
            {
                auto found = worker.connections.find(id);

                if (found == worker.connections.end())
                {
                    return;
                }

                found->second.feeding = false;

                // The rest of the body can't be read, the answer closes the connection
                if (!more)
                {
                    found->second.stream_keep_alive = false;
                    found->second.body_left = 0;
                    found->second.pending.clear();
                }

                pump_stream(worker, id);
            });

            return;
        }

        connection.feeding = true;
        connection.exchange->finish([&worker, id](Response response)
        {
            auto found = worker.connections.find(id);

            if (found == worker.connections.end())
            {
                return;
            }

            found->second.feeding = false;
            send_answer(worker, id, std::move(response));
        });
    }

    // Ask the route on the thread pool, the body waits in the pending bytes meanwhile
    void open_stream(Worker &worker, uint64_t id, const ansekai::http::Route &route, std::string_view head, uint64_t body_size)
    {
        Connection &connection = worker.connections.at(id);
        auto copy = std::make_shared<std::string>(head);

        connection.busy = true;
        connection.body_left = body_size;

        bool accepted = worker.blocking.submit([&worker, &route, id, copy, body_size, secure = connection.tls != nullptr, peer = connection.peer]
        {
            Request request;
            uint64_t size = 0;
            ansekai::http::parse_head(*copy, request, size);
            request.secure = secure;
            request.peer = peer;

            bool keep_alive = request.keep_alive();
            std::expected<std::shared_ptr<Exchange>, Response> opened = std::unexpected(ansekai::http::error_response(500, "internal_error"));

            try
            {
                if (auto stop = worker.router.gate(request))
                {
                    opened = std::unexpected(*stop);
                }
                else
                {
                    opened = route.open(request, body_size, {worker.loop, worker.blocking});
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << request.method << " " << request.path << " failed: " << error.what() << std::endl;
            }

            auto result = std::make_shared<decltype(opened)>(std::move(opened));

            worker.loop.post([&worker, id, result, keep_alive]
            {
                auto found = worker.connections.find(id);

                if (found == worker.connections.end())
                {
                    return;
                }

                Connection &connection = found->second;

                // A proxy that is still sending fails on a connection that closes under it, so the answer goes now and the body is read to the bin
                if (!*result && connection.body_left > 0 && connection.body_left <= kMaxDiscard)
                {
                    const Response &refusal = result->error();

                    connection.draining = true;

                    if (send_bytes(worker, id, ansekai::http::response_head(refusal, false)) && send_bytes(worker, id, refusal.body))
                    {
                        drain_body(worker, id);
                    }

                    return;
                }

                // The body was never read, the bytes after it can't be trusted
                if (!*result)
                {
                    bool clean = keep_alive && connection.body_left == 0;

                    connection.busy = false;
                    connection.body_left = 0;
                    respond(worker, id, result->error(), clean);

                    if (clean && worker.connections.contains(id))
                    {
                        serve(worker, id);
                    }

                    return;
                }

                connection.exchange = std::move(**result);
                connection.stream_keep_alive = keep_alive;
                connection.stream.set_write_limits(kStreamHighWater, kStreamLowWater);
                connection.stream.on_drain([&worker, id] { pull_answer(worker, id); });
                pump_stream(worker, id);
            });
        });

        if (!accepted)
        {
            connection.busy = false;
            connection.body_left = 0;
            respond(worker, id, ansekai::http::error_response(503, "busy"), false);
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

        send_bytes(worker, id, ansekai::http::make_frame(opcode, text));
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
            ansekai::http::parse_request(*copy, request);
            request.secure = secure;
            request.peer = peer;

            auto game_id = std::make_shared<std::string>();
            auto refused = std::make_shared<Response>(request.header("Sec-WebSocket-Version") == kSocketVersion ? worker.sockets.accept(request, *game_id) : ansekai::http::error_response(400, "bad_request"));
            auto answer = std::make_shared<std::string>(ansekai::http::socket_accept_key(request.header("Sec-WebSocket-Key")));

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
                connection.channel = ansekai::realtime::hub().channel(*game_id, [&worker, id](const std::string &text, bool binary)
                {
                    worker.loop.post([&worker, id, text, binary] { send_socket(worker, id, binary ? Opcode::Binary : Opcode::Text, text); });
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
            respond(worker, id, ansekai::http::error_response(503, "busy"), false);
        }
    }

    // Run a message on the thread pool, messages of a client run one at a time
    void run_socket_message(Worker &worker, uint64_t id, std::string message, bool binary)
    {
        Connection &connection = worker.connections.at(id);

        connection.busy = true;

        bool accepted = worker.blocking.submit([&worker, id, game_id = connection.game_id, peer = connection.peer, channel = connection.channel, message = std::move(message), binary]
        {
            auto answer = std::make_shared<std::string>(worker.sockets.message(game_id, peer, channel, message, binary));

            worker.loop.post([&worker, id, answer]
            {
                auto connection = worker.connections.find(id);

                if (connection == worker.connections.end())
                {
                    return;
                }

                connection->second.busy = false;

                if (!answer->empty())
                {
                    send_socket(worker, id, static_cast<uint8_t>(answer->front()) >= 0x80 ? Opcode::Binary : Opcode::Text, *answer);
                }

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

        if (!send_bytes(worker, id, ansekai::http::make_frame(Opcode::Close, "")))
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
            FrameStatus status = ansekai::http::read_frame(std::string_view(connection.pending).substr(done), frame);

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

            // Only messages and their continuation frames are left, a message can't start inside another one
            bool first = frame.opcode == Opcode::Text || frame.opcode == Opcode::Binary;

            if (first != connection.message.empty() || connection.message.size() + frame.payload.size() > ansekai::http::kMaxSocketMessage)
            {
                worker.connections.erase(id);
                return;
            }

            if (first)
            {
                connection.binary = frame.opcode == Opcode::Binary;
            }

            connection.message += frame.payload;

            if (frame.last)
            {
                run_socket_message(worker, id, std::exchange(connection.message, {}), connection.binary);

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
            uint64_t body_size = 0;
            auto head = ansekai::http::parse_head(data, request, body_size);

            // A streaming route takes its body in pieces, so the size limit of the others doesn't stop it
            if (head.status == ParseStatus::Done)
            {
                const auto *route = worker.router.find(request);

                if (route != nullptr && route->mode == RouteMode::Stream)
                {
                    open_stream(worker, id, *route, data.substr(0, head.consumed), body_size);

                    if (!worker.connections.contains(id) || connection.closing)
                    {
                        return;
                    }

                    done += head.consumed;
                    break;
                }
            }

            auto result = ansekai::http::parse_request(data, request);

            if (result.status == ParseStatus::Incomplete)
            {
                break;
            }

            if (result.status != ParseStatus::Done)
            {
                int status = result.status == ParseStatus::TooLarge ? 431 : result.status == ParseStatus::Unsupported ? 501 : 400;

                // The rest of the bytes can't be trusted after this
                respond(worker, id, ansekai::http::error_response(status, "bad_request"), false);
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
std::string ansekai::http::peer_address(int fd)
{
    sockaddr_storage address{};
    socklen_t size = sizeof(address);

    if (getpeername(fd, reinterpret_cast<sockaddr *>(&address), &size) != 0)
    {
        return "";
    }

    return tsunagi::net::Address(reinterpret_cast<const sockaddr *>(&address), size).ip();
}

Server::Server(ServerOptions options)
    : options_(std::move(options)), blocking_(options_.blocking_threads, options_.blocking_queue)
{
    if (!options_.tls_certificate.empty())
    {
        tls_ = std::make_unique<ansekai::tls::Context>(options_.tls_certificate, options_.tls_key);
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
    tsunagi::Loop loop({.entries = kEntries});

    Worker worker{loop, router_, blocking_, sockets_, {}};

    auto accept = [&worker](AcceptResult accepted, const ansekai::tls::Context *tls)
    {
        if (!accepted)
        {
            std::cerr << "accept failed: " << accepted.error().message() << std::endl;
            return;
        }

        uint64_t id = worker.next_id++;
        std::string peer = ansekai::http::peer_address(accepted->fd());
        auto &connection = worker.connections.emplace(id, Connection{std::move(*accepted), std::move(peer)}).first->second;

        if (tls != nullptr)
        {
            connection.tls = std::make_unique<ansekai::tls::Session>(*tls);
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

            if (connection.pending.size() > (connection.body_left > 0 ? kMaxStreamPending : kMaxPending))
            {
                worker.connections.erase(id);
                return;
            }

            if (connection.exchange)
            {
                pump_stream(worker, id);
            }
            else if (connection.draining)
            {
                drain_body(worker, id);
            }
            else if (!connection.busy)
            {
                serve(worker, id);
            }
        });
    };

    auto listener = Listener::listen(loop, options_.address, options_.port, {.port_mode = tsunagi::PortMode::Shared});

    listener.on_accept([&accept](AcceptResult accepted) { accept(std::move(accepted), nullptr); });

    std::optional<Listener> secure_listener;

    if (tls_)
    {
        secure_listener = Listener::listen(loop, options_.tls_address, options_.tls_port, {.port_mode = tsunagi::PortMode::Shared});
        secure_listener->on_accept([&accept, this](AcceptResult accepted) { accept(std::move(accepted), tls_.get()); });
    }

    // Every few seconds the WebSockets of games that stopped close, their clients come back and are refused
    tsunagi::Timer sweep(loop);

    if (worker.sockets.closed)
    {
        sweep.every(kSocketSweep, [&worker]
        {
            std::vector<uint64_t> closing;

            for (const auto &[id, connection] : worker.connections)
            {
                if (!connection.game_id.empty() && !connection.closing && !connection.busy && worker.sockets.closed(connection.game_id))
                {
                    closing.push_back(id);
                }
            }

            for (uint64_t id : closing)
            {
                if (worker.connections.contains(id))
                {
                    close_socket(worker, id);
                }
            }
        });
    }

    loop.run();
}
