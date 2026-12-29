#include "ansekai/http/server.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/http/websocket.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/metrics/metrics.hpp"

#include "tsunagi/tsunagi.hpp"

#include <nlohmann/json.hpp>

#include <netinet/tcp.h>
#include <openssl/crypto.h>
#include <sys/socket.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <expected>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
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
using json = nlohmann::json;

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
constexpr std::size_t kStreamPause = 2 * 1024 * 1024;        // Body bytes that wait for the disk above this stop the reading, TCP slows the peer down
constexpr std::size_t kStreamResume = 512 * 1024;            // and below this the reading goes on
constexpr std::size_t kStreamHighWater = 1024 * 1024;        // An answer waits for the peer above this,
constexpr std::size_t kStreamLeast = 32 * 1024;              // or above less when many files go out at once
constexpr uint64_t kMaxDiscard = 256 * 1024 * 1024; // A refused body is read to the end up to this, proxies break on a connection that closes under them
constexpr std::chrono::seconds kSlowRequest(1); // A blocking request above this is logged with where its time went
constexpr std::string_view kSocketPath = "/api/socket";
constexpr std::string_view kFileSocketPath = "/api/socket/file"; // One file on a WebSocket of its own, beside the one of the calls
constexpr std::string_view kSocketVersion = "13";
constexpr std::chrono::seconds kSocketSweep(2);
constexpr std::chrono::seconds kIdleSweep(5);
constexpr std::chrono::seconds kRequestTime(30); // A request that started arriving must be whole by then, a client that sends a byte now and then holds nothing
constexpr std::chrono::minutes kIdleTime(5);     // Above the two minutes Caddy keeps a connection, so it never sends on one that just closed
constexpr std::chrono::minutes kDrainTime(2);    // A refused body is read to the end within this, a client that sends it a byte now and then holds nothing
constexpr std::chrono::seconds kUnheardTime(30); // A request that gets no answer holds its connection this long, clients wait ten seconds or so
constexpr std::chrono::seconds kUploadQuiet(60); // An upload that sends nothing this long, while the server reads, is given up
constexpr std::chrono::seconds kReadQuiet(120);  // Bytes that wait for a client this long without one of them read, it is gone or holds them on purpose
constexpr std::chrono::seconds kCloseTime(30);   // The last bytes of a connection go out within this, or while the client takes some of them now and then
constexpr std::size_t kHeldHigh = 32 * 1024 * 1024; // Bytes that wait for all clients of a thread; above it the ones that hold the most go,
constexpr std::size_t kHeldLow = 16 * 1024 * 1024;  // until this much is left. The memory of the writes is twice that, everyone else never finds it full
constexpr std::size_t kHeldLook = 4 * 1024 * 1024;  // Bytes a thread sends before it looks at them again
constexpr std::size_t kHeldByFiles = 8 * 1024 * 1024; // What all files on their way out keep waiting together, slow downloads are no reason to cut one
constexpr std::size_t kJobsOfLane = 64;             // Requests of one address that wait for a thread,
constexpr std::size_t kSharesOfQueue = 4;           // and a game has a quarter of the queue

namespace
{
    // For the alerts: what the thread pool answered since they last looked
    std::atomic<uint64_t> counted_requests{0};
    std::atomic<uint64_t> counted_failed{0};
    std::atomic<uint64_t> counted_slow{0};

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
        std::string counts_for = {}; // The game whose share of the threads its messages take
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
        bool unheard = false;      // Its request gets no answer, the connection stays until the client gives the request up
        bool file_socket = false;  // A WebSocket that carries one file, its exchange gets the bytes of binary messages
        bool file_head = false;    // Its head came, what follows is bytes
        bool file_skip = false;    // The exchange wants no more bytes, the rest is thrown away until its answer
        bool file_answered = false; // The answer went out while bytes still come, they are read to the bin so the client hears it
        std::string file_in = {};  // Bytes of binary messages that didn't go to the exchange yet
        std::chrono::steady_clock::time_point opened = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point heard = opened; // The last bytes from the client
        std::chrono::steady_clock::time_point waiting_since = {}; // Part of a request is here since then
        std::chrono::steady_clock::time_point changed = opened;   // It started to drain a body or to close, or became a file socket
        std::chrono::steady_clock::time_point moved = opened;     // The client last took some of the bytes that wait for it, or none waited
        std::chrono::steady_clock::time_point took = opened;      // It last took some, that says it is there like anything it sends
        std::chrono::steady_clock::time_point pinged = opened;
        std::size_t left = 0; // Bytes that waited for the client at the last look
        std::optional<ansekai::core::Places::Place> place = std::nullopt; // Among the connections of its address
        std::size_t head_scanned = 0; // Pending bytes known to hold no end of a head, the next search starts near there
        std::size_t request_size = 0; // The whole first request once its head was read, the pieces of its body wait without another parse
        bool spoke = false; // A first request came, before that the time to send one counts from the opening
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
        std::chrono::steady_clock::time_point quiet_until = {}; // A full memory of writes is told once a second, not for every connection it takes
        std::size_t sent = 0;                                   // Bytes that went out since the last look at what waits
        std::shared_ptr<std::atomic<std::size_t>> jobs = std::make_shared<std::atomic<std::size_t>>(0); // On the thread pool, each comes back to this worker
    };

    // A job of the pool that comes back to its worker: a worker that ends waits for all of them, and one that throws still answers
    ansekai::http::Returning returning_to(const Worker &worker)
    {
        return ansekai::http::Returning(worker.jobs);
    }

    void serve(Worker &worker, uint64_t id);

    // Close a connection for a reason, a client only sees it close, so one with a request that got no answer says why in the log
    void drop(Worker &worker, uint64_t id, std::string_view reason, bool always = false)
    {
        auto found = worker.connections.find(id);

        if (found == worker.connections.end())
        {
            return;
        }

        auto now = std::chrono::steady_clock::now();

        // A refused body that drains or a streamed answer whose head went out already had its answer
        const Connection &connection = found->second;
        bool unanswered = connection.busy && !connection.closing && !connection.draining && !connection.answering && !connection.unheard;

        if (unanswered || (always && now >= worker.quiet_until))
        {
            std::cerr << "dropped a connection of " << connection.peer << (unanswered ? " with a request in flight" : "") << ": " << reason << std::endl;

            if (always)
            {
                worker.quiet_until = now + std::chrono::seconds(1);
            }
        }

        worker.connections.erase(found);
    }

    // How much of a file waits for a slow client before the next piece is read, the files of a thread share what may wait. Every file has the same
    // part, so one that opens takes some of the others
    void limit_writes(Worker &worker)
    {
        auto files = static_cast<std::size_t>(std::ranges::count_if(worker.connections, [](const auto &entry) { return entry.second.exchange != nullptr; }));
        std::size_t high = std::clamp(kHeldByFiles / std::max<std::size_t>(files, 1), kStreamLeast, kStreamHighWater);

        for (auto &[id, connection] : worker.connections)
        {
            if (connection.exchange)
            {
                connection.stream.set_write_limits(high, high / 4);
            }
        }
    }

    // The writes of a thread share one memory. Clients that read nothing fill it: the ones that hold the most go before it is full,
    // or the next one to write would find no room and lose its connection for what they did
    void make_room(Worker &worker)
    {
        std::vector<std::pair<std::size_t, uint64_t>> holding;
        std::size_t held = 0;

        for (const auto &[id, connection] : worker.connections)
        {
            if (std::size_t bytes = connection.stream.pending_bytes(); bytes > 0)
            {
                held += bytes;
                holding.emplace_back(bytes, id);
            }
        }

        worker.sent = 0;

        if (held <= kHeldHigh)
        {
            return;
        }

        std::ranges::sort(holding, std::greater<>());

        for (const auto &[bytes, id] : holding)
        {
            if (held <= kHeldLow)
            {
                return;
            }

            held -= bytes;
            drop(worker, id, "the clients read too slowly and it holds the most", true);
        }
    }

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
            drop(worker, id, "the memory for writes is full", true);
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
        worker.sent += first.size() + second.size();

        if (worker.sent > kHeldLook)
        {
            make_room(worker);
        }

        return worker.connections.contains(id);
    }

    // The last bytes are on their way, the connection goes once the client took them or after a while
    void finish_connection(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);

        connection.closing = true;
        connection.changed = std::chrono::steady_clock::now();
        connection.stream.shutdown([&worker, id](WriteResult)
        {
            worker.connections.erase(id);
        });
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
            drop(worker, id, "TLS couldn't write");
            return false;
        }

        return send_raw(worker, id, connection.tls->output());
    }

    // A body faster than the disk waits in the kernel: the reading stops above a limit and goes on once the exchange took most of it
    void pace(Worker &worker, uint64_t id)
    {
        auto found = worker.connections.find(id);

        if (found == worker.connections.end() || found->second.closing)
        {
            return;
        }

        Connection &connection = found->second;
        std::size_t waiting = connection.pending.size() + connection.file_in.size();
        bool streaming = connection.exchange || connection.file_socket || connection.body_left > 0 || connection.draining;

        if (!connection.stream.recv_paused() && streaming && waiting > kStreamPause)
        {
            connection.stream.pause_recv();
        }
        else if (connection.stream.recv_paused() && (waiting < kStreamResume || !streaming))
        {
            connection.stream.resume_recv();
        }
    }

    // Nothing goes out for this request and nothing after it runs: a proxy between here and the client would answer a connection that closes
    void leave_unheard(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);

        connection.unheard = true;
        connection.busy = true;
        connection.changed = std::chrono::steady_clock::now();
    }

    // Send the response and close the connection if it is the last one
    void respond(Worker &worker, uint64_t id, const Response &response, bool keep_alive)
    {
        if (response.unheard)
        {
            leave_unheard(worker, id);
            return;
        }

        Connection &connection = worker.connections.at(id);

        // A client that sends request after request and reads no answer: they would wait in the memory of the writes that every connection shares,
        // and the one that found it full would go, maybe another one. This one goes now
        if (!connection.stream.writable())
        {
            drop(worker, id, "the client doesn't read its answers", true);
            return;
        }

        std::string head = ansekai::http::response_head(response, keep_alive);

        if (connection.tls)
        {
            if (!connection.tls->write(head) || !connection.tls->write(response.body))
            {
                drop(worker, id, "TLS couldn't write the answer");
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

        finish_connection(worker, id);
    }

    // Where a job stands in line: each address in a lane of its own, and the lanes of a game together have a share of the queue and of the threads.
    // A flood of one address or one game waits behind itself, the panel and the other games go on.
    // Only a key that was checked says which game it is: anyone can send a key that is none, or the key of another game from its own address
    ansekai::core::Lane lane_of(const Worker &worker, const std::string &visitor, std::string_view key, const std::string &game = "")
    {
        std::string address = ansekai::limits::source_of(visitor);
        std::string known = !game.empty() || key.empty() || !worker.sockets.game_of ? game : worker.sockets.game_of(key);

        if (known.empty())
        {
            return {"visitor:" + address, "visitor:" + address};
        }

        return {"game:" + known + "|" + address, "game:" + known};
    }

    ansekai::core::Lane lane_of(const Worker &worker, const Connection &connection, const Request &request)
    {
        std::string_view key = request.header("X-Ansekai-Key");
        std::string query = key.empty() ? request.query_value("key") : std::string();

        return lane_of(worker, ansekai::http::visitor(connection.peer, request), key.empty() ? std::string_view(query) : key);
    }

    // Run a request on the thread pool, the answer comes back to the thread of the loop
    void run_blocking(Worker &worker, uint64_t id, std::string_view bytes, const ansekai::core::Lane &lane)
    {
        Connection &connection = worker.connections.at(id);

        // Pending bytes change while the job runs, so it has its own copy
        auto copy = std::make_shared<std::string>(bytes);

        bool secure = connection.tls != nullptr;

        connection.busy = true;

        auto queued = std::chrono::steady_clock::now();
        bool accepted = worker.blocking.submit(lane, [&worker, id, copy, secure, peer = connection.peer, queued, returning = returning_to(worker)]
        {
            Request request;
            ansekai::http::parse_request(*copy, request);
            request.secure = secure;
            request.peer = ansekai::http::visitor(peer, request);

            auto started = std::chrono::steady_clock::now();
            auto response = std::make_shared<Response>(worker.router.handle(request));
            bool keep_alive = request.keep_alive();
            auto done = std::chrono::steady_clock::now();

            counted_requests++;
            counted_failed += response->status >= 500 ? 1 : 0;
            ansekai::metrics::request(response->status, std::chrono::duration_cast<std::chrono::microseconds>(done - queued));
            counted_slow += done - queued > kSlowRequest ? 1 : 0;

            // A request a person waits a second for is worth a line: whether it waited for a free thread or its own work took long
            if (done - queued > kSlowRequest)
            {
                auto ms = [](auto duration) { return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count(); };

                std::cerr << "slow request " << request.method << " " << request.path << ": waited " << ms(started - queued) << " ms for a thread, ran "
                          << ms(done - started) << " ms" << std::endl;
            }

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

                if (keep_alive && !response->unheard && worker.connections.contains(id))
                {
                    serve(worker, id);
                }
            });
        });

        if (!accepted)
        {
            Request request;
            Response busy = ansekai::http::busy_response();

            ansekai::http::parse_request(*copy, request);
            busy.unheard = worker.router.unheard(request);
            connection.busy = false;
            respond(worker, id, busy, false);
        }
    }

    // Close after the last bytes, or go on with the next request
    void end_stream(Worker &worker, uint64_t id, bool keep_alive)
    {
        Connection &connection = worker.connections.at(id);

        connection.exchange.reset();
        connection.stream.set_write_limits(kStreamHighWater, kStreamHighWater / 4); // The limit of a file, not of what comes after it
        connection.busy = false;
        connection.feeding = false;
        connection.answering = false;
        pace(worker, id);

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

            finish_connection(worker, id);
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

            if (connection.unheard)
            {
                leave_unheard(worker, id);
                pace(worker, id);
                return;
            }

            end_stream(worker, id, false);
            return;
        }

        pace(worker, id);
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
            connection.stream.set_write_limits(kStreamHighWater, kStreamHighWater / 4);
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

                // The handler took no more, like a disk that filled up: the answer goes now and the rest of the body is read to the bin,
                // a client that is still sending would otherwise meet a reset before it reads the answer
                if (!more && found->second.body_left > 0 && found->second.body_left <= kMaxDiscard)
                {
                    found->second.feeding = true;
                    found->second.exchange->finish([&worker, id](Response response)
                    {
                        auto refused = worker.connections.find(id);

                        if (refused == worker.connections.end())
                        {
                            return;
                        }

                        refused->second.feeding = false;
                        refused->second.exchange.reset();
                        refused->second.draining = true;
                        refused->second.changed = std::chrono::steady_clock::now();

                        if (send_bytes(worker, id, ansekai::http::response_head(response, false)) && send_bytes(worker, id, response.body))
                        {
                            drain_body(worker, id);
                        }
                    });

                    return;
                }

                // The rest of the body can't be read, the answer closes the connection
                if (!more)
                {
                    found->second.stream_keep_alive = false;
                    found->second.body_left = 0;
                    found->second.pending.clear();
                }

                pump_stream(worker, id);
                pace(worker, id);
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
    void open_stream(Worker &worker, uint64_t id, const ansekai::http::Route &route, std::string_view head, uint64_t body_size, const ansekai::core::Lane &lane)
    {
        Connection &connection = worker.connections.at(id);
        auto copy = std::make_shared<std::string>(head);

        connection.busy = true;
        connection.body_left = body_size;

        bool accepted = worker.blocking.submit(lane, [&worker, &route, id, copy, body_size, secure = connection.tls != nullptr, peer = connection.peer, returning = returning_to(worker)]
        {
            Request request;
            uint64_t size = 0;
            ansekai::http::parse_head(*copy, request, size);
            request.secure = secure;
            request.peer = ansekai::http::visitor(peer, request);

            bool keep_alive = request.keep_alive();
            std::expected<std::shared_ptr<Exchange>, Response> opened = std::unexpected(ansekai::http::error_response(500, "internal_error"));

            try
            {
                if (auto stop = worker.router.gate(request))
                {
                    opened = std::unexpected(*stop);
                }
                else if (auto guarded = worker.router.guard(request); guarded.stop)
                {
                    opened = std::unexpected(std::move(*guarded.stop));
                }
                else
                {
                    opened = route.open(request, body_size, {worker.loop, worker.blocking, worker.jobs});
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
                    connection.changed = std::chrono::steady_clock::now();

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
                limit_writes(worker);
                connection.stream.on_drain([&worker, id] { pull_answer(worker, id); });
                pump_stream(worker, id);
            });
        });

        if (!accepted)
        {
            connection.busy = false;
            connection.body_left = 0;
            respond(worker, id, ansekai::http::busy_response(), false);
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
    // The upgrade was decided: a refusal goes back as HTTP, a yes makes the connection a WebSocket
    // later reads the frames on the next turn of the loop, after the caller took the bytes of the upgrade away
    void finish_socket(Worker &worker, uint64_t id, const std::string &game_id, const Response &refused, const std::string &answer, const std::string &visitor, bool later)
    {
        auto found = worker.connections.find(id);

        if (found == worker.connections.end())
        {
            return;
        }

        Connection &connection = found->second;

        connection.busy = false;

        if (refused.status != 0)
        {
            respond(worker, id, refused, false);
            return;
        }

        // Every message of the socket comes from who opened it
        connection.peer = visitor;
        connection.game_id = game_id;
        connection.counts_for = worker.sockets.counts_for ? worker.sockets.counts_for(game_id) : game_id;
        connection.channel = ansekai::realtime::hub().channel(game_id, [&worker, id](const std::string &text, bool binary)
        {
            worker.loop.post([&worker, id, text, binary] { send_socket(worker, id, binary ? Opcode::Binary : Opcode::Text, text); });
        });

        if (!send_bytes(worker, id, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + answer + "\r\n\r\n"))
        {
            return;
        }

        if (!later)
        {
            serve(worker, id);
            return;
        }

        worker.loop.post([&worker, id]
        {
            if (worker.connections.contains(id))
            {
                serve(worker, id);
            }
        });
    }

    void open_socket(Worker &worker, uint64_t id, std::string_view bytes)
    {
        Connection &connection = worker.connections.at(id);

        Request request;

        ansekai::http::parse_request(bytes, request);

        // A ticket of a room is checked in memory, its socket opens here: a crowd that joins at once never waits for the pool
        if (worker.sockets.accept_quick)
        {
            request.secure = connection.tls != nullptr;

            std::string visitor = ansekai::http::visitor(connection.peer, request);
            std::string game_id;

            request.peer = visitor;

            if (auto decided = request.header("Sec-WebSocket-Version") == kSocketVersion ? worker.sockets.accept_quick(request, game_id) : std::nullopt)
            {
                finish_socket(worker, id, game_id, *decided, ansekai::http::socket_accept_key(request.header("Sec-WebSocket-Key")), visitor, true);
                return;
            }
        }

        auto copy = std::make_shared<std::string>(bytes);

        connection.busy = true;

        bool accepted = worker.blocking.submit(lane_of(worker, connection, request), [&worker, id, copy, secure = connection.tls != nullptr, peer = connection.peer, returning = returning_to(worker)]
        {
            Request request;
            ansekai::http::parse_request(*copy, request);
            request.secure = secure;
            request.peer = ansekai::http::visitor(peer, request);

            auto game_id = std::make_shared<std::string>();
            auto refused = std::make_shared<Response>(ansekai::http::error_response(503, "database_unavailable"));

            // The connection waits for this answer, whatever goes wrong it gets one
            try
            {
                *refused = request.header("Sec-WebSocket-Version") == kSocketVersion ? worker.sockets.accept(request, *game_id) : ansekai::http::error_response(400, "bad_request");
            }
            catch (const std::exception &error)
            {
                std::cerr << "opening a WebSocket failed: " << error.what() << std::endl;
            }

            auto answer = std::make_shared<std::string>(ansekai::http::socket_accept_key(request.header("Sec-WebSocket-Key")));
            auto visitor = std::make_shared<std::string>(request.peer);

            worker.loop.post([&worker, id, game_id, refused, answer, visitor] { finish_socket(worker, id, *game_id, *refused, *answer, *visitor, false); });
        });

        if (!accepted)
        {
            connection.busy = false;
            respond(worker, id, ansekai::http::busy_response(), false);
        }
    }

    // Run a message on the thread pool, messages of a client run one at a time
    void run_socket_message(Worker &worker, uint64_t id, std::string message, bool binary)
    {
        Connection &connection = worker.connections.at(id);

        connection.busy = true;

        auto text = std::make_shared<std::string>(std::move(message));
        bool accepted = worker.blocking.submit(lane_of(worker, connection.peer, "", connection.counts_for),
                                               [&worker, id, game_id = connection.game_id, peer = connection.peer, channel = connection.channel, text, binary, returning = returning_to(worker)]
        {
            auto answer = std::make_shared<std::string>();

            // A message that fails loses only its answer, the next one of the socket still has its turn
            try
            {
                *answer = worker.sockets.message(game_id, peer, channel, *text, binary);
            }
            catch (const std::exception &error)
            {
                std::cerr << "a message of a WebSocket failed: " << error.what() << std::endl;
            }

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

        // The pool is full: the message gets busy or is dropped, the player keeps its connection and the next message goes on
        // Hundreds of players that join a room at once used to lose their connections here, all in the same moment
        if (!accepted)
        {
            auto now = std::chrono::steady_clock::now();

            connection.busy = false;

            if (now >= worker.quiet_until)
            {
                std::cerr << "a message of a WebSocket found the thread pool full, it got busy and the connection stays" << std::endl;
                worker.quiet_until = now + std::chrono::seconds(1);
            }

            // The loop of frames that called this goes on with the next message
            if (std::string refusal = worker.sockets.refuse ? worker.sockets.refuse(connection.game_id, *text, binary) : ""; !refusal.empty())
            {
                send_socket(worker, id, static_cast<uint8_t>(refusal.front()) >= 0x80 ? Opcode::Binary : Opcode::Text, refusal);
            }
        }
    }

    void close_socket(Worker &worker, uint64_t id)
    {
        if (!send_bytes(worker, id, ansekai::http::make_frame(Opcode::Close, "")))
        {
            return;
        }

        finish_connection(worker, id);
    }

    bool wants_file_socket(const Request &request)
    {
        return request.method == "GET" && request.path == kFileSocketPath && !request.header("Sec-WebSocket-Key").empty();
    }

    void serve_file_socket(Worker &worker, uint64_t id);

    // The answer of the exchange: a text message with its status, its headers and a short body, then the long body in binary messages
    void file_answer(Worker &worker, uint64_t id, Response response)
    {
        Connection &connection = worker.connections.at(id);
        json headers = json::object();

        for (const auto &[name, value] : response.headers)
        {
            if (name == "ETag" || name == "Content-Range")
            {
                headers[name] = value;
            }
        }

        if (!response.content_type.empty())
        {
            headers["Content-Type"] = response.content_type;
        }

        json body = response.body.empty() ? json() : ansekai::core::parse_json(response.body);
        json head = {{"status", response.status}, {"headers", headers}, {"body", body.is_discarded() ? json() : body}};

        if (response.length)
        {
            head["length"] = *response.length;
        }

        connection.feeding = false;
        send_socket(worker, id, Opcode::Text, head.dump());

        if (!worker.connections.contains(id))
        {
            return;
        }

        if (!response.length || *response.length == 0)
        {
            connection.exchange.reset();

            // Closing under a client that still sends would reset the connection before it read the answer
            if (connection.body_left > 0)
            {
                connection.file_answered = true;
                connection.file_skip = true;
                connection.file_in.clear();
                return;
            }

            close_socket(worker, id);
            return;
        }

        connection.answer_left = *response.length;
        connection.answering = true;
        worker.loop.next_tick([&worker, id] { serve_file_socket(worker, id); });
    }

    // The bytes of a download go out in binary messages, the next one waits whenever the peer reads slower
    void pull_file(Worker &worker, uint64_t id)
    {
        auto found = worker.connections.find(id);

        if (found == worker.connections.end() || !found->second.answering || found->second.feeding)
        {
            return;
        }

        Connection &connection = found->second;

        if (connection.answer_left == 0)
        {
            connection.answering = false;
            connection.exchange.reset();
            close_socket(worker, id);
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

            if (piece.empty() || piece.size() > connection.answer_left)
            {
                worker.connections.erase(id);
                return;
            }

            connection.feeding = false;
            connection.answer_left -= piece.size();
            send_socket(worker, id, Opcode::Binary, piece);

            if (worker.connections.contains(id))
            {
                worker.loop.next_tick([&worker, id] { pull_file(worker, id); });
            }
        });
    }

    // Give the bytes that came to the exchange, then ask for its answer
    void pump_file(Worker &worker, uint64_t id)
    {
        Connection &connection = worker.connections.at(id);

        if (!connection.exchange || connection.feeding || connection.answering)
        {
            return;
        }

        if (!connection.file_in.empty() && !connection.file_skip)
        {
            std::size_t take = std::min(connection.file_in.size(), kStreamPiece);
            std::string piece = connection.file_in.substr(0, take);

            connection.file_in.erase(0, take);
            connection.feeding = true;
            connection.exchange->write(std::move(piece), [&worker, id](bool more)
            {
                auto found = worker.connections.find(id);

                if (found == worker.connections.end())
                {
                    return;
                }

                found->second.feeding = false;

                // The rest of the bytes can't be taken, the answer says why
                if (!more)
                {
                    found->second.file_skip = true;
                    found->second.file_in.clear();
                }

                pump_file(worker, id);

                // Frames that waited behind the paused reading can be taken now
                if (worker.connections.contains(id) && !worker.connections.at(id).busy)
                {
                    serve_file_socket(worker, id);
                }

                pace(worker, id);
            });

            return;
        }

        if (connection.body_left > 0 && !connection.file_skip)
        {
            return;
        }

        connection.feeding = true;
        connection.exchange->finish([&worker, id](Response response)
        {
            if (worker.connections.contains(id))
            {
                file_answer(worker, id, std::move(response));
            }
        });
    }

    // The head names the file, the route opens it on the thread pool while the first bytes wait
    void open_file(Worker &worker, uint64_t id, std::string head)
    {
        Connection &connection = worker.connections.at(id);

        connection.busy = true;
        connection.file_head = true;

        // The head has the key of its game, the ticket of the panel names no game this thread knows
        json named = ansekai::core::parse_json(head);
        std::string key = named.is_object() && named.contains("key") && named["key"].is_string() ? named["key"].get<std::string>() : "";
        bool accepted = worker.blocking.submit(lane_of(worker, connection.peer, key),
                                               [&worker, id, head = std::move(head), secure = connection.tls != nullptr, peer = connection.peer, returning = returning_to(worker)]
        {
            uint64_t size = 0;
            std::expected<std::shared_ptr<Exchange>, Response> opened = std::unexpected(ansekai::http::error_response(500, "internal_error"));

            try
            {
                opened = worker.sockets.file(head, peer, secure, {worker.loop, worker.blocking, worker.jobs}, size);
            }
            catch (const std::exception &error)
            {
                std::cerr << "file socket failed: " << error.what() << std::endl;
            }

            auto result = std::make_shared<decltype(opened)>(std::move(opened));

            worker.loop.post([&worker, id, result, size]
            {
                auto found = worker.connections.find(id);

                if (found == worker.connections.end())
                {
                    return;
                }

                Connection &connection = found->second;

                connection.busy = false;

                if (!*result)
                {
                    connection.body_left = size;
                    connection.feeding = true; // Nothing more goes to an exchange, the answer closes the socket
                    file_answer(worker, id, result->error());

                    if (worker.connections.contains(id) && worker.connections.at(id).file_answered)
                    {
                        serve_file_socket(worker, id);
                    }

                    return;
                }

                connection.exchange = std::move(**result);
                connection.body_left = size;
                limit_writes(worker);
                connection.stream.on_drain([&worker, id] { pull_file(worker, id); });
                serve_file_socket(worker, id);
            });
        });

        if (!accepted)
        {
            connection.busy = false;
            connection.feeding = true;
            file_answer(worker, id, ansekai::http::busy_response());
        }
    }

    // The frames of a file socket: a text message for the head, then binary messages with the bytes of an upload
    void serve_file_socket(Worker &worker, uint64_t id)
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

            if (frame.opcode == Opcode::Ping || frame.opcode == Opcode::Pong)
            {
                if (frame.opcode == Opcode::Ping)
                {
                    send_socket(worker, id, Opcode::Pong, frame.payload);
                }

                if (!worker.connections.contains(id))
                {
                    return;
                }

                continue;
            }

            bool first = frame.opcode == Opcode::Text || frame.opcode == Opcode::Binary;

            if (first)
            {
                connection.binary = frame.opcode == Opcode::Binary;
            }

            // The head is one text message, then only bytes of the upload, never more than it said
            if (!connection.file_head)
            {
                if (connection.binary || (first != connection.message.empty()) || connection.message.size() + frame.payload.size() > ansekai::http::kMaxSocketMessage)
                {
                    worker.connections.erase(id);
                    return;
                }

                connection.message += frame.payload;

                if (frame.last)
                {
                    open_file(worker, id, std::exchange(connection.message, {}));

                    if (!worker.connections.contains(id))
                    {
                        return;
                    }
                }

                continue;
            }

            if (!connection.binary || frame.payload.size() > connection.body_left)
            {
                worker.connections.erase(id);
                return;
            }

            connection.body_left -= frame.payload.size();

            if (!connection.file_skip)
            {
                connection.file_in += frame.payload;
            }
        }

        connection.pending.erase(0, done);
        pace(worker, id);

        if (connection.file_answered)
        {
            if (connection.body_left == 0)
            {
                close_socket(worker, id);
            }

            return;
        }

        if (connection.exchange)
        {
            pump_file(worker, id);

            if (worker.connections.contains(id))
            {
                pull_file(worker, id);
            }
        }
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
                // Inputs of rooms and the like go straight on, the pool stays for what needs the database
                if (worker.sockets.quick)
                {
                    if (auto answer = worker.sockets.quick(connection.game_id, connection.message, connection.binary))
                    {
                        connection.message.clear();

                        if (!answer->empty())
                        {
                            send_socket(worker, id, static_cast<uint8_t>(answer->front()) >= 0x80 ? Opcode::Binary : Opcode::Text, *answer);

                            if (!worker.connections.contains(id))
                            {
                                return;
                            }
                        }

                        continue;
                    }
                }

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

        if (connection.file_socket)
        {
            serve_file_socket(worker, id);
            return;
        }

        while (done < connection.pending.size() && !connection.busy)
        {
            std::string_view data = std::string_view(connection.pending).substr(done);

            // A body that comes a few bytes at a time waits until all of it is here, its head was read once
            if (done == 0 && connection.request_size > 0 && data.size() < connection.request_size)
            {
                break;
            }

            // A head that comes a few bytes at a time is searched for its end only in the new bytes: each piece searching all of it again
            // costs a CPU the square of the bytes, up to the size limit of a head, past that the parse below refuses it
            if (done == 0 && connection.head_scanned > 0)
            {
                std::size_t from = connection.head_scanned > 3 ? connection.head_scanned - 3 : 0;

                if (data.find("\r\n\r\n", from) == std::string_view::npos && data.size() <= ansekai::http::kMaxRequestSize)
                {
                    connection.head_scanned = data.size();
                    break;
                }
            }

            Request request;
            uint64_t body_size = 0;
            auto head = ansekai::http::parse_head(data, request, body_size);

            if (head.status == ParseStatus::Incomplete && data.find("\r\n\r\n") == std::string_view::npos)
            {
                connection.head_scanned = done == 0 ? data.size() : 0;
            }

            // A streaming route takes its body in pieces, so the size limit of the others doesn't stop it
            if (head.status == ParseStatus::Done)
            {
                const auto *route = worker.router.find(request);

                if (route != nullptr && route->mode == RouteMode::Stream)
                {
                    open_stream(worker, id, *route, data.substr(0, head.consumed), body_size, lane_of(worker, connection, request));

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
                // The parse said yes to the size, so it is within the limit of the route
                if (done == 0 && head.status == ParseStatus::Done)
                {
                    connection.request_size = head.consumed + body_size;
                }

                break;
            }

            if (result.status != ParseStatus::Done)
            {
                int status = result.status == ParseStatus::TooLarge ? 431 : result.status == ParseStatus::Unsupported ? 501 : 400;

                // More than this road takes, and its client would take that for the end of it. The body is read and nobody answers
                if (result.status == ParseStatus::TooLarge && head.status == ParseStatus::Done && body_size <= kMaxDiscard && worker.router.unheard(request))
                {
                    connection.pending.erase(0, done + head.consumed);
                    connection.body_left = body_size;
                    connection.unheard = true;
                    connection.draining = true;
                    connection.changed = std::chrono::steady_clock::now();
                    drain_body(worker, id);
                    return;
                }

                // The rest of the bytes can't be trusted after this
                respond(worker, id, ansekai::http::error_response(status, "bad_request"), false);
                return;
            }

            // A file socket is checked with its head, the upgrade needs nothing
            if (worker.sockets.file && wants_file_socket(request))
            {
                if (request.header("Sec-WebSocket-Version") != kSocketVersion)
                {
                    respond(worker, id, ansekai::http::error_response(400, "bad_request"), false);
                    return;
                }

                done += result.consumed;
                connection.pending.erase(0, done);
                connection.file_socket = true;
                connection.changed = std::chrono::steady_clock::now();
                connection.peer = ansekai::http::visitor(connection.peer, request);

                if (send_bytes(worker, id, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                                               ansekai::http::socket_accept_key(request.header("Sec-WebSocket-Key")) + "\r\n\r\n"))
                {
                    serve_file_socket(worker, id);
                }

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
                run_blocking(worker, id, data.substr(0, result.consumed), lane_of(worker, connection, request));

                if (!worker.connections.contains(id) || connection.closing)
                {
                    return;
                }

                done += result.consumed;
                break;
            }

            bool keep_alive = request.keep_alive();

            request.secure = connection.tls != nullptr;
            request.peer = ansekai::http::visitor(connection.peer, request);

            auto started = std::chrono::steady_clock::now();
            Response response = worker.router.handle(request);

            ansekai::metrics::request(response.status, std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started));
            respond(worker, id, std::move(response), keep_alive);

            // Slow peers can cost the connection in respond()
            if (!keep_alive || !worker.connections.contains(id))
            {
                return;
            }

            done += result.consumed;
        }

        connection.pending.erase(0, done);

        // What was searched belonged to the requests that are gone
        if (done > 0)
        {
            connection.head_scanned = 0;
            connection.request_size = 0;
        }
    }
} // namespace

/**
 * Who sent a request
 */
namespace
{
    std::string frontend_secret;
} // namespace

void ansekai::http::set_frontend_secret(std::string secret)
{
    frontend_secret = std::move(secret);
}

bool ansekai::http::from_frontend(const std::string &peer, const Request &request)
{
    bool local = peer.starts_with("127.") || peer == "::1" || peer.starts_with("::ffff:127.");
    std::string_view told = request.header("X-Ansekai-Frontend");

    return local && !frontend_secret.empty() && told.size() == frontend_secret.size() && CRYPTO_memcmp(told.data(), frontend_secret.data(), told.size()) == 0;
}

std::string ansekai::http::visitor(const std::string &peer, const Request &request)
{
    std::string_view told = request.header("X-Ansekai-Client");

    return !told.empty() && from_frontend(peer, request) ? std::string(told) : peer;
}

/**
 * What the thread pool answered since the last call
 */
ansekai::http::Counts ansekai::http::take_counts()
{
    return {counted_requests.exchange(0), counted_failed.exchange(0), counted_slow.exchange(0)};
}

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
    : options_(std::move(options)), places_(options_.address_limit, ansekai::core::descriptors_for_connections() / 2),
      blocking_(options_.blocking_threads, ansekai::core::PoolLimits{.queue = options_.blocking_queue,
                                                                     .lane = kJobsOfLane,
                                                                     .group = std::max<std::size_t>(options_.blocking_queue / kSharesOfQueue, 1),
                                                                     .running = std::max(options_.blocking_threads / 2, 1u)})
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
            catch (const std::exception &error)
            {
                std::cerr << "worker failed: " << error.what() << std::endl;
            }
        });
    }
}

namespace
{
    // The system asks a silent client whether it is there and gives up on bytes nobody acks: a client that lost its network never closes by itself
    void watch_line(int fd)
    {
        int on = 1;
        int idle = 60;
        int interval = 15;
        int count = 4;
        auto unacked = static_cast<unsigned>(std::chrono::duration_cast<std::chrono::milliseconds>(kReadQuiet).count()); // Also for a client that reads nothing

        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
        setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, &unacked, sizeof(unacked));
    }
} // namespace

/**
 * Serve on the current thread
 */
void Server::work()
{
    tsunagi::Loop loop({.entries = kEntries});

    Worker worker{loop, router_, blocking_, sockets_, {}};

    // Whatever ends this worker, its jobs on the pool still point at it: they come back first
    struct WaitForJobs
    {
        const Worker &worker;

        ~WaitForJobs()
        {
            while (*worker.jobs > 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
    } wait_for_jobs{worker};

    auto accept = [this, &worker](AcceptResult accepted, const ansekai::tls::Context *tls)
    {
        if (!accepted)
        {
            std::cerr << "accept failed: " << accepted.error().message() << std::endl;
            return;
        }

        std::string peer = ansekai::http::peer_address(accepted->fd());
        bool here = peer.starts_with("127.") || peer == "::1" || peer.starts_with("::ffff:127.");
        auto place = places_.take(peer, !here);

        // One address with hundreds of connections, or a process with no descriptor to spare: this one closes as it came
        if (!place)
        {
            return;
        }

        watch_line(accepted->fd());

        uint64_t id = worker.next_id++;
        auto &connection = worker.connections.emplace(id, Connection{std::move(*accepted), std::move(peer)}).first->second;

        connection.place = std::move(place);

        if (tls != nullptr)
        {
            connection.tls = std::make_unique<ansekai::tls::Session>(*tls);
        }

        connection.stream.on_recv([&worker, id](RecvResult data)
        {
            // Connection is closed or failed
            if (!data || data->empty())
            {
                drop(worker, id, data ? std::string("the client closed it") : "reading failed: " + data.error().message());
                return;
            }

            auto &connection = worker.connections.at(id);

            if (connection.closing)
            {
                return;
            }

            connection.heard = std::chrono::steady_clock::now();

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
                    drop(worker, id, "TLS failed");
                    return;
                }
            }
            else
            {
                connection.pending += data->data();
            }

            // The bytes of a file come while its head is checked, they wait like the body of an upload over HTTP
            // A body stops the reading long before this, only what was on its way when it stopped can still come
            if (connection.pending.size() > (connection.body_left > 0 || connection.file_socket ? kMaxStreamPending : kMaxPending))
            {
                drop(worker, id, "too many bytes came while a request ran");
                return;
            }

            connection.spoke = connection.spoke || !connection.pending.empty();
            pace(worker, id);

            if (connection.file_socket)
            {
                if (!connection.busy)
                {
                    serve_file_socket(worker, id);
                }
            }
            else if (connection.exchange)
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

    // A connection that holds a part of a request too long, or nothing for minutes, closes: open sockets that send nothing cost an attacker nothing
    tsunagi::Timer idle(loop);

    idle.every(kIdleSweep, [&worker, socket_quiet = options_.socket_quiet]
    {
        auto now = std::chrono::steady_clock::now();
        std::vector<uint64_t> closing;
        std::vector<uint64_t> asking;

        make_room(worker);

        for (auto &[id, connection] : worker.connections)
        {
            // The client took some of what waited for it, or nothing waits
            std::size_t waits = connection.stream.pending_bytes();

            if (waits == 0 || waits < connection.left)
            {
                connection.moved = now;
                connection.took = connection.left > 0 ? now : connection.took;
            }

            connection.left = waits;

            // The last bytes went out long ago or the client takes no more of them, or it reads none of what is there for it. One that reads slowly
            // gets all of its answer
            if ((connection.closing && now - connection.changed > kCloseTime && now - connection.took > kCloseTime) || now - connection.moved > kReadQuiet)
            {
                closing.push_back(id);
                continue;
            }

            // A WebSocket that says nothing is asked, the answer counts like anything else it sends
            if ((connection.channel || connection.file_socket) && !connection.closing)
            {
                // A ping stands behind the bytes that wait, a client that takes them is there
                if (now - std::max(connection.heard, connection.took) > socket_quiet && !connection.stream.recv_paused())
                {
                    closing.push_back(id);
                    continue;
                }

                if (now - std::max(connection.heard, connection.pinged) > socket_quiet / 3)
                {
                    connection.pinged = now;
                    asking.push_back(id);
                }
            }

            // The body of an upload over HTTP keeps coming while the server reads it
            if (connection.exchange && !connection.file_socket && connection.body_left > 0 && !connection.stream.recv_paused() && now - connection.heard > kUploadQuiet)
            {
                closing.push_back(id);
                continue;
            }

            // A refused body that crawls in holds the connection only so long
            if (connection.draining && !connection.closing && now - connection.changed > kDrainTime)
            {
                closing.push_back(id);
                continue;
            }

            // A file socket brings its head like a request, and while the server reads its upload, its bytes keep coming
            if (connection.file_socket && !connection.closing && !connection.busy &&
                ((!connection.file_head && now - connection.changed > kRequestTime) ||
                 (connection.file_head && connection.body_left > 0 && !connection.stream.recv_paused() && now - connection.heard > kUploadQuiet)))
            {
                closing.push_back(id);
                continue;
            }

            // Its client gave the request up long ago
            if (connection.unheard && !connection.draining && now - connection.changed > kUnheardTime)
            {
                closing.push_back(id);
                continue;
            }

            // WebSockets, streams and requests that run have times of their own
            if (connection.channel || connection.file_socket || connection.exchange || connection.busy || connection.draining || connection.closing)
            {
                connection.waiting_since = {};
                continue;
            }

            if (connection.pending.empty())
            {
                connection.waiting_since = {};

                if ((!connection.spoke && now - connection.opened > kRequestTime) || (connection.spoke && now - connection.heard > kIdleTime))
                {
                    closing.push_back(id);
                }
            }
            else if (connection.waiting_since == std::chrono::steady_clock::time_point{})
            {
                connection.waiting_since = now;
            }
            else if (now - connection.waiting_since > kRequestTime)
            {
                closing.push_back(id);
            }
        }

        for (uint64_t id : closing)
        {
            drop(worker, id, "it sent or read nothing in time");
        }

        for (uint64_t id : asking)
        {
            if (worker.connections.contains(id))
            {
                send_socket(worker, id, Opcode::Ping, "");
            }
        }
    });

    loop.run();
}
