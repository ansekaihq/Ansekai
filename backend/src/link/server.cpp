#include "ansekai/link/server.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/places.hpp"
#include "ansekai/http/server.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/link/cipher.hpp"

#include "tsunagi/tsunagi.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

/**
 * Usings
 */
using ansekai::core::ThreadPool;
using ansekai::link::Handlers;
using ansekai::link::Server;
using ansekai::link::ServerOptions;
using ansekai::link::Session;
using ansekai::link::SessionTable;
using ansekai::link::Transport;
using ansekai::link::Turn;

using tsunagi::net::Address;
using tsunagi::net::tcp::AcceptResult;
using tsunagi::net::tcp::Listener;
using tsunagi::net::tcp::Stream;
using tsunagi::net::udp::UdpSocket;

/**
 * Constants
 */
constexpr unsigned kEntries = 1024;
constexpr unsigned kBufferCount = 1024;
constexpr unsigned kBufferSize = 2048;
constexpr unsigned kBlockingThreads = 8;
constexpr std::size_t kBlockingQueue = 1024;

constexpr uint8_t kVersion = 1;
constexpr std::size_t kIdSize = 16;
constexpr std::size_t kHeaderSize = 1 + kIdSize + 8;
constexpr std::size_t kMessageHeaderSize = 1 + 4;
constexpr std::size_t kFrameHeaderSize = 4;
constexpr std::size_t kMaxFrame = 16 * 1024;

constexpr uint8_t kRequest = 1;
constexpr uint8_t kResponse = 2;
constexpr uint8_t kPush = 3;
constexpr uint8_t kProbe = 4;     // To a new address of a session, the client sends its body back
constexpr uint8_t kProbeBack = 5; // The body of the probe, from the address it went to
constexpr std::size_t kProbeSize = 8;
constexpr uint64_t kUnprovenShare = 3; // An address that didn't prove itself gets this many times what it sent, like QUIC
constexpr std::chrono::milliseconds kProbeAgain(250);
constexpr std::size_t kProvenKept = 4;
constexpr uint8_t kFromClient = 0;
constexpr uint8_t kFromServer = 1;

constexpr std::chrono::seconds kExpirePeriod(10);
constexpr std::chrono::seconds kSweepEvery(10);
constexpr std::chrono::seconds kFirstPacket(30); // A connection brings a packet of a session within this, an open socket that says nothing costs an attacker nothing
constexpr std::chrono::minutes kQuiet(5);         // Like a session, a connection without a packet of one this long closes

namespace
{
    struct Connection
    {
        Stream stream;
        std::string ip;
        std::string pending = {};
        std::chrono::steady_clock::time_point opened = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point heard = {}; // The last packet of a session, nothing before the first
        std::weak_ptr<Session> session = {};              // The one that sent it
        std::optional<ansekai::core::Places::Place> place = std::nullopt; // Among the connections of its address
    };

    // Everything of the thread of the server
    struct State
    {
        tsunagi::Loop &loop;
        UdpSocket &socket;
        SessionTable &sessions;
        const Handlers &handlers;
        ThreadPool &blocking;
        std::unordered_map<uint64_t, Connection> connections;
        uint64_t next_connection = 0;
        std::multimap<std::chrono::steady_clock::time_point, std::weak_ptr<Session>> later = {}; // Each once: what waits in it goes on then
        tsunagi::Timer again = tsunagi::Timer(loop);
    };

    struct Route
    {
        Transport via;
        uint64_t connection;
        Address peer;
        std::string ip;
    };

    void put_number(std::string &out, uint64_t value, int size)
    {
        for (int index = size - 1; index >= 0; index--)
        {
            out.push_back(static_cast<char>(value >> (index * 8) & 0xff));
        }
    }

    uint64_t read_number(std::string_view data)
    {
        uint64_t value = 0;

        for (char byte : data)
        {
            value = value << 8 | static_cast<unsigned char>(byte);
        }

        return value;
    }

    // Two directions share a key, so the direction is a part of the nonce
    std::string nonce_of(uint8_t direction, std::string_view counter)
    {
        std::string nonce(ansekai::link::kNonceSize - counter.size(), '\0');

        nonce[0] = static_cast<char>(direction);
        nonce += counter;

        return nonce;
    }

    void send_bytes(State &state, Session &session, std::string_view packet)
    {
        if (session.via == Transport::Udp)
        {
            // What doesn't fit the share of an address that didn't prove itself is dropped like a lost packet, a response is sent again when asked
            if (!std::ranges::contains(session.proven_ips, session.ip))
            {
                if (session.unproven_out + packet.size() > session.unproven_in * kUnprovenShare)
                {
                    return;
                }

                session.unproven_out += packet.size();
            }

            auto buffer = state.loop.allocate(packet.size());

            if (buffer)
            {
                buffer->append(packet);
                state.socket.send_to(std::move(*buffer), session.peer);
            }

            return;
        }

        auto connection = state.connections.find(session.connection);

        if (connection == state.connections.end())
        {
            return;
        }

        auto buffer = state.loop.allocate(kFrameHeaderSize + packet.size());

        // A peer that doesn't read has no place in the memory
        if (!buffer || !connection->second.stream.writable())
        {
            state.connections.erase(connection);
            return;
        }

        std::string frame;
        put_number(frame, packet.size(), kFrameHeaderSize);

        buffer->append(frame);
        buffer->append(packet);
        connection->second.stream.write(std::move(*buffer));
    }

    void send_message(State &state, Session &session, uint8_t kind, uint32_t id, std::string_view text)
    {
        std::string header(1, static_cast<char>(kVersion));
        header += session.id;
        put_number(header, ++session.send_counter, 8);

        std::string message(1, static_cast<char>(kind));
        put_number(message, id, 4);
        message += text;

        std::string nonce = nonce_of(kFromServer, std::string_view(header).substr(1 + kIdSize));

        send_bytes(state, session, header + ansekai::link::seal(session.cipher, session.key, nonce, header, message));
    }

    bool run_message(State &state, const std::shared_ptr<Session> &session, uint32_t id, const std::string &text, bool keep = true);
    void run_waiting(State &state, const std::shared_ptr<Session> &session);

    // JSON starts with a brace, the binary format of rooms with a byte from 0x80
    bool binary(std::string_view text)
    {
        return !text.empty() && static_cast<uint8_t>(text.front()) >= 0x80;
    }

    // Look at the sessions whose time came, and again when the next one is due
    void look_later(State &state)
    {
        if (state.later.empty())
        {
            return;
        }

        auto wait = std::max<std::chrono::nanoseconds>(state.later.begin()->first - std::chrono::steady_clock::now(), std::chrono::milliseconds(1));

        state.again.after(wait, [&state]
        {
            for (auto now = std::chrono::steady_clock::now(); !state.later.empty() && state.later.begin()->first <= now;)
            {
                auto session = state.later.begin()->second.lock();

                state.later.erase(state.later.begin());

                if (session)
                {
                    session->looked_after = false;
                    run_waiting(state, session);
                }
            }

            look_later(state);
        });
    }

    // Run the messages whose turn it is, a call holds up the ones behind it until it is done
    void run_waiting(State &state, const std::shared_ptr<Session> &session)
    {
        while (session->running.empty())
        {
            auto id = session->turn(std::chrono::steady_clock::now());

            if (!id)
            {
                // A call of a room goes on when the one before it had its time to come, its client may say nothing until then
                if (auto due = session->goes_on(); due && !session->looked_after)
                {
                    session->looked_after = true;

                    if (state.later.emplace(*due, session) == state.later.begin())
                    {
                        look_later(state);
                    }
                }

                return;
            }

            const Session::Waiting &message = session->waiting.at(*id);
            bool input = message.turn == Turn::Follows && binary(message.text);

            // A newer input ran already, this one would bring back what the player did before
            if (input && *id < session->newest_input)
            {
                session->take(*id);
                send_message(state, *session, kResponse, *id, "");
                continue;
            }

            // The threads have no room for it: it keeps its place, and the next packet of the client tries again
            if (!run_message(state, session, *id, message.text, !input))
            {
                return;
            }

            session->newest_input = input ? *id : session->newest_input;
            session->take(*id);
        }
    }

    void finish_message(State &state, const std::shared_ptr<Session> &session, uint32_t id, std::string answer, bool keep)
    {
        session->running.erase(id);

        send_message(state, *session, kResponse, id, answer);

        // The empty answers of many inputs would take the places of those a client may ask for again
        if (keep)
        {
            session->keep_answer(id, std::move(answer), std::chrono::steady_clock::now());
        }

        if (session->ordered)
        {
            run_waiting(state, session);
        }
    }

    // The push runs on any thread, the session is only touched on the thread of the loop
    std::shared_ptr<ansekai::realtime::Channel> open_channel(State &state, const std::shared_ptr<Session> &session)
    {
        // A push of bytes goes like one of text, the client tells them apart by the first byte
        return ansekai::realtime::hub().channel(session->game_id, [&state, weak = std::weak_ptr<Session>(session)](const std::string &text, bool)
        {
            state.loop.post([&state, weak, text]
            {
                if (auto session = weak.lock())
                {
                    send_message(state, *session, kPush, 0, text);
                }
            });
        });
    }

    // Run the message on the thread pool, the answer comes back to the thread of the loop. False when the pool has no room for it
    bool run_message(State &state, const std::shared_ptr<Session> &session, uint32_t id, const std::string &text, bool keep)
    {
        session->running.insert(id);

        if (!session->channel)
        {
            session->channel = open_channel(state, session);
        }

        const char *transport = session->via == Transport::Tcp ? "tcp" : "udp";

        // Each address of a game stands in line by itself and the game has a share of the threads, nobody waits in front of the others
        ansekai::core::Lane lane{session->counts_for + "|" + ansekai::limits::source_of(session->ip), session->counts_for};
        bool accepted = state.blocking.submit(lane, [&state, session, id, transport, ip = session->ip, channel = session->channel, text, keep]
        {
            auto answer = std::make_shared<std::string>();

            // The next message of the session waits for this one, one that fails loses only its answer
            try
            {
                *answer = state.handlers.run(session->game_id, transport, ip, channel, text);
            }
            catch (const std::exception &error)
            {
                std::cerr << "a message over " << transport << " failed: " << error.what() << std::endl;
            }

            state.loop.post([&state, session, id, answer, keep]
            {
                finish_message(state, session, id, std::move(*answer), keep);
            });
        });

        if (!accepted)
        {
            session->running.erase(id);
        }

        return accepted;
    }

    void take_message(State &state, const std::shared_ptr<Session> &session, std::string_view message)
    {
        if (message.size() < kMessageHeaderSize || static_cast<uint8_t>(message[0]) != kRequest)
        {
            return;
        }

        auto id = static_cast<uint32_t>(read_number(message.substr(1, 4)));
        std::string text(message.substr(kMessageHeaderSize));

        // The answer of this one was lost
        if (auto answer = session->responses.find(id); answer != session->responses.end())
        {
            send_message(state, *session, kResponse, id, answer->second.text);
            return;
        }

        if (session->running.contains(id))
        {
            return;
        }

        if (!session->ordered)
        {
            run_message(state, session, id, text);
            return;
        }

        auto turn = state.handlers.turn(session->game_id, text);
        auto now = std::chrono::steady_clock::now();

        if (!session->is_new(id))
        {
            // The empty answer of a move or an input isn't kept, one that comes again gets it again
            if (turn != Turn::Ordered && binary(text) && !session->waiting.contains(id))
            {
                send_message(state, *session, kResponse, id, "");
            }
        }
        else if (auto answer = turn == Turn::Passes ? state.handlers.quick(session->game_id, text) : std::nullopt)
        {
            session->came(id, now);
            send_message(state, *session, kResponse, id, *answer);
        }
        else if (session->wait(id, text, turn))
        {
            session->came(id, now);
        }
        else if (session->via == Transport::Tcp)
        {
            // Over UDP a call that finds no room comes again, over TCP nobody sends it again
            session->came(id, now);
            send_message(state, *session, kResponse, id, state.handlers.refusal(session->game_id, text));
        }

        run_waiting(state, session);
    }

    // An IPv4 client on a dual socket looks like ::ffff:1.2.3.4, the same client over HTTP like 1.2.3.4
    std::string plain_ip(std::string_view ip)
    {
        return std::string(ip.starts_with("::ffff:") ? ip.substr(7) : ip);
    }

    // Where the packet came from: TCP proves its address with the handshake, a new UDP address gets a probe and a small share until it sends it back
    void take_route(State &state, Session &session, const Route &route, std::string_view packet, std::string_view message)
    {
        std::string ip = plain_ip(route.ip);
        bool moved = route.via != session.via || route.connection != session.connection || ip != session.ip || route.peer.port() != session.peer.port();

        session.via = route.via;
        session.connection = route.connection;
        session.peer = route.peer;
        session.ip = ip;

        auto prove = [&session](const std::string &address)
        {
            if (!std::ranges::contains(session.proven_ips, address))
            {
                session.proven_ips.push_back(address);
            }

            if (session.proven_ips.size() > kProvenKept)
            {
                session.proven_ips.erase(session.proven_ips.begin());
            }

            session.probe.clear();
        };

        if (route.via == Transport::Tcp)
        {
            prove(ip);
        }

        if (std::ranges::contains(session.proven_ips, ip))
        {
            session.probe.clear();
            return;
        }

        if (moved)
        {
            session.unproven_in = 0;
            session.unproven_out = 0;
            session.probe.clear();
        }

        session.unproven_in += packet.size();

        // The probe went to this address and came back from it: the client is there
        if (!session.probe.empty() && message.size() > kMessageHeaderSize && static_cast<uint8_t>(message[0]) == kProbeBack &&
            message.substr(kMessageHeaderSize) == session.probe)
        {
            prove(ip);
            return;
        }

        auto now = std::chrono::steady_clock::now();

        if (session.probe.empty() || now - session.probed >= kProbeAgain)
        {
            session.probe = ansekai::auth::random_token(kProbeSize);
            session.probed = now;
            send_message(state, session, kProbe, 0, session.probe);
        }
    }

    // A packet that fails any check gets no answer, nothing here must help someone who probes the port
    // A packet of a session, false for one that isn't
    bool take_packet(State &state, std::string_view packet, const Route &route)
    {
        if (packet.size() < kHeaderSize + ansekai::link::kTagSize || static_cast<uint8_t>(packet[0]) != kVersion)
        {
            return false;
        }

        auto session = state.sessions.find(packet.substr(1, kIdSize));

        if (!session)
        {
            return false;
        }

        std::string_view header = packet.substr(0, kHeaderSize);
        std::string_view counter = header.substr(1 + kIdSize);
        std::string nonce = nonce_of(kFromClient, counter);

        auto message = ansekai::link::open(session->cipher, session->key, nonce, header, packet.substr(kHeaderSize));

        if (!message || !session->accept_counter(read_number(counter)))
        {
            return false;
        }

        session->last_seen = std::chrono::steady_clock::now();
        session->heard = true;
        take_route(state, *session, route, packet, *message);

        if (auto connection = route.via == Transport::Tcp ? state.connections.find(route.connection) : state.connections.end(); connection != state.connections.end())
        {
            connection->second.session = session;
        }

        take_message(state, session, *message);

        return true;
    }

    void take_stream_bytes(State &state, uint64_t id)
    {
        Connection &connection = state.connections.at(id);
        std::size_t done = 0;

        while (connection.pending.size() - done >= kFrameHeaderSize)
        {
            std::size_t size = read_number(std::string_view(connection.pending).substr(done, kFrameHeaderSize));

            if (size > kMaxFrame)
            {
                state.connections.erase(id);
                return;
            }

            if (connection.pending.size() - done - kFrameHeaderSize < size)
            {
                break;
            }

            std::string packet = connection.pending.substr(done + kFrameHeaderSize, size);

            done += kFrameHeaderSize + size;

            bool known = take_packet(state, packet, {Transport::Tcp, id, {}, connection.ip});

            // A failed write can close the connection
            if (!state.connections.contains(id))
            {
                return;
            }

            if (known)
            {
                connection.heard = std::chrono::steady_clock::now();
            }
        }

        connection.pending.erase(0, done);
    }
} // namespace

Server::Server(ServerOptions options, SessionTable &sessions, Handlers handlers)
    : options_(std::move(options)), sessions_(sessions), handlers_(std::move(handlers)),
      blocking_(kBlockingThreads, ansekai::core::PoolLimits{.queue = kBlockingQueue, .lane = 64, .group = kBlockingQueue / 4, .running = kBlockingThreads / 2})
{
}

/**
 * Serve on the current thread
 */
void Server::run()
{
    tsunagi::Loop loop({.entries = kEntries, .buffer_count = kBufferCount, .buffer_size = kBufferSize});

    auto listener = Listener::listen(loop, options_.address, options_.tcp_port);
    auto socket = UdpSocket::bind(loop, options_.address, options_.udp_port);

    State state{loop, socket, sessions_, handlers_, blocking_, {}};
    ansekai::core::Places places(options_.address_limit, ansekai::core::descriptors_for_connections() / 2);

    listener.on_accept([&state, &places](AcceptResult accepted)
    {
        if (!accepted)
        {
            std::cerr << "accept failed: " << accepted.error().message() << std::endl;
            return;
        }

        std::string ip = ansekai::http::peer_address(accepted->fd());
        auto place = places.take(ip);

        // One address with hundreds of connections: this one closes as it came
        if (!place)
        {
            return;
        }

        uint64_t id = state.next_connection++;
        auto &connection = state.connections.emplace(id, Connection{std::move(*accepted), std::move(ip)}).first->second;

        connection.place = std::move(place);

        connection.stream.on_recv([&state, id](tsunagi::net::tcp::RecvResult data)
        {
            if (!data || data->empty())
            {
                state.connections.erase(id);
                return;
            }

            auto &connection = state.connections.at(id);

            connection.pending += data->data();

            if (connection.pending.size() > kFrameHeaderSize + kMaxFrame * 2)
            {
                state.connections.erase(id);
                return;
            }

            take_stream_bytes(state, id);
        });
    });

    std::chrono::steady_clock::time_point told; // Outside of the callback, the socket calls copies of it

    socket.on_recv([&state, &told](tsunagi::net::udp::RecvResult packet)
    {
        if (!packet)
        {
            // The socket goes on by itself, an error that stays would write ten lines a second
            if (auto now = std::chrono::steady_clock::now(); now - told > std::chrono::seconds(10))
            {
                told = now;
                std::cerr << "recv failed: " << packet.error().message() << std::endl;
            }

            return;
        }

        if (!packet->truncated)
        {
            take_packet(state, packet->data.data(), {Transport::Udp, 0, packet->from, packet->from.ip()});
        }
    });

    tsunagi::Timer expire(loop);

    expire.every(kExpirePeriod, [&state] { state.sessions.expire(); });

    // Connections that never brought a packet of a session, or stopped bringing them
    tsunagi::Timer sweep(loop);

    sweep.every(kSweepEvery, [&state]
    {
        auto now = std::chrono::steady_clock::now();

        std::erase_if(state.connections, [now](const auto &entry)
        {
            const Connection &connection = entry.second;

            if (connection.heard == std::chrono::steady_clock::time_point{})
            {
                return now - connection.opened > kFirstPacket;
            }

            // A session is on one connection, the ones it left behind close soon
            auto session = connection.session.lock();
            bool current = session && session->via == Transport::Tcp && session->connection == entry.first;

            return now - connection.heard > (current ? std::chrono::seconds(kQuiet) : kFirstPacket);
        });
    });

    loop.run();
}
