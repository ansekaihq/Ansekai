#include "ansekai/webtransport/server.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/http/request.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/network/quic_client.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/players/stopped.hpp"
#include "ansekai/plugins/replica.hpp"
#include "ansekai/realtime/hub.hpp"
#include "ansekai/rooms/rooms.hpp"

#include <tsunagi/tsunagi.hpp>

#include <nghttp3/nghttp3.h>
#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_ossl.h>

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <unordered_map>

/**
 * Usings
 */
using ansekai::webtransport::Server;
using tsunagi::net::udp::UdpSocket;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kCidSize = 18;
constexpr std::size_t kMaxPacket = 1452;         // Bytes of one UDP packet this server writes
constexpr std::size_t kMaxDatagram = 1100;       // A packet of a room above this goes on the stream, a datagram has to fit one packet
constexpr std::size_t kMaxStreamBuffer = 1 << 20; // Bytes that wait on one stream, a player that doesn't read is dropped
constexpr std::size_t kMaxRoomPacket = 64 * 1024;
constexpr uint64_t kMaxSessions = 4;
constexpr uint64_t kStreamWindow = 1 << 20;
constexpr uint64_t kConnectionWindow = 4 << 20;
constexpr uint64_t kMaxStreams = 64;
constexpr std::chrono::seconds kIdleTimeout(30);
constexpr std::chrono::seconds kCheckEvery(2); // Sessions of rooms that ended close this often
constexpr int64_t kFakeControlStream = (int64_t{1} << 60) + 3; // nghttp3 writes its own SETTINGS there and they go nowhere, ours have WebTransport in them

// Values of HTTP/3 and WebTransport, the old drafts too so browsers of the last years find what they look for
constexpr uint64_t kStreamTypeControl = 0x00;
constexpr uint64_t kStreamTypeWebTransport = 0x54;
constexpr uint64_t kWebTransportBidi = 0x41;
constexpr uint64_t kFrameSettings = 0x04;
constexpr std::array<std::pair<uint64_t, uint64_t>, 11> kSettings = {{
    {0x01, 0},                 // QPACK_MAX_TABLE_CAPACITY, no dynamic table
    {0x07, 0},                 // QPACK_BLOCKED_STREAMS
    {0x08, 1},                 // ENABLE_CONNECT_PROTOCOL
    {0x33, 1},                 // H3_DATAGRAM
    {0xffd277, 1},             // H3_DATAGRAM of the drafts
    {0x2b603742, 1},           // ENABLE_WEBTRANSPORT of the drafts
    {0xc671706a, kMaxSessions}, // WEBTRANSPORT_MAX_SESSIONS of draft 7
    {0x14e9cd29, kMaxSessions}, // WT_MAX_SESSIONS
    {0x2b61, kConnectionWindow}, // WT_INITIAL_MAX_DATA
    {0x2b64, kMaxStreams},      // WT_INITIAL_MAX_STREAMS_UNI
    {0x2b65, kMaxStreams},      // WT_INITIAL_MAX_STREAMS_BIDI
}};

namespace
{
    std::mutex info_mutex;
    json running_info = nullptr;

    ngtcp2_tstamp now_ns()
    {
        return static_cast<ngtcp2_tstamp>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    void put_varint(std::string &out, uint64_t value)
    {
        if (value < 0x40)
        {
            out.push_back(static_cast<char>(value));
        }
        else if (value < 0x4000)
        {
            out.push_back(static_cast<char>(0x40 | (value >> 8)));
            out.push_back(static_cast<char>(value));
        }
        else if (value < 0x40000000)
        {
            for (int shift = 24; shift >= 0; shift -= 8)
            {
                out.push_back(static_cast<char>((shift == 24 ? 0x80 : 0) | ((value >> shift) & 0xff)));
            }
        }
        else
        {
            for (int shift = 56; shift >= 0; shift -= 8)
            {
                out.push_back(static_cast<char>((shift == 56 ? 0xc0 : 0) | ((value >> shift) & 0xff)));
            }
        }
    }

    // A varint of QUIC, false while the bytes aren't all there
    bool take_varint(std::string_view data, std::size_t &position, uint64_t &value)
    {
        if (position >= data.size())
        {
            return false;
        }

        std::size_t size = std::size_t{1} << (static_cast<uint8_t>(data[position]) >> 6);

        if (data.size() - position < size)
        {
            return false;
        }

        value = static_cast<uint8_t>(data[position]) & 0x3f;

        for (std::size_t index = 1; index < size; index++)
        {
            value = (value << 8) | static_cast<uint8_t>(data[position + index]);
        }

        position += size;

        return true;
    }

    std::string cid_key(const uint8_t *data, std::size_t size)
    {
        return {reinterpret_cast<const char *>(data), size};
    }

    // Bytes given to a stream of QUIC, they stay until the other side acks them
    struct Outgoing
    {
        std::string data;
        uint64_t base = 0;       // The stream offset of data[0]
        std::size_t written = 0; // Bytes handed to QUIC
        bool blocked = false;
        bool fin = false;
        bool fin_written = false;

        bool waiting() const
        {
            return written < data.size() || (fin && !fin_written);
        }

        void acked(uint64_t offset, uint64_t length)
        {
            uint64_t end = offset + length;

            if (end <= base)
            {
                return;
            }

            std::size_t drop = static_cast<std::size_t>(std::min<uint64_t>(end - base, written));

            data.erase(0, drop);
            base += drop;
            written -= drop;
        }
    };
} // namespace

namespace ansekai::webtransport
{
    struct Connection;

    // A WebTransport session: the CONNECT stream of HTTP/3 and the room it reached
    struct Session
    {
        uint64_t id = 0; // For pushes from other threads
        int64_t connect_stream = -1;
        int64_t data_stream = -1; // The first stream the player opened, what must arrive goes there
        std::string socket_game; // A game for the modules, a room and a player for a room
        std::shared_ptr<ansekai::realtime::Channel> channel;
        std::deque<std::string> waiting; // Packets for the player before it opened its stream
        bool module = false;              // The calls of the modules like on the WebSocket, not a room
        std::string ip;
        bool busy = false;                // A call of the modules runs, the next ones wait like on the WebSocket
        std::deque<std::string> calls;
    };

    // A stream of QUIC as this server sees it
    struct Stream
    {
        enum class Kind
        {
            Unknown,
            Http,
            WebTransport,
            Ignored,
            Peer, // A call of a member, its answer goes back on it
        };

        Kind kind = Kind::Unknown;
        std::string head;    // Bytes until the kind is known
        std::string in;      // Packets of a room that aren't whole yet
        int64_t session = -1;
        Outgoing out;        // Only streams this server writes itself
    };

    struct Connection
    {
        Server::State *server = nullptr;
        ngtcp2_conn *conn = nullptr;
        nghttp3_conn *h3 = nullptr;
        SSL *ssl = nullptr;
        ngtcp2_crypto_ossl_ctx *crypto = nullptr;
        ngtcp2_crypto_conn_ref ref{};
        tsunagi::net::Address address;
        std::string peer_ip;
        ngtcp2_sockaddr_union local_address{};
        ngtcp2_sockaddr_union remote_address{};
        std::vector<std::string> cids;
        std::map<int64_t, Stream> streams;
        std::map<int64_t, Session> sessions; // By CONNECT stream
        std::map<int64_t, std::string> requests; // Path and protocol of a CONNECT while its headers come
        std::map<int64_t, std::string> protocols;
        std::map<int64_t, std::string> methods;
        int64_t control_stream = -1;
        std::deque<std::string> datagrams; // With their quarter stream id in front
        std::unique_ptr<tsunagi::Timer> timer;
        bool closing = false;
        bool draining = false;
        int peer = -1; // A connection of a member and not of a browser, known with the first stream
        uint64_t id = 0;
        ngtcp2_ccerr error{};
    };

    struct Server::State
    {
        Options options;
        std::optional<tsunagi::Loop> loop; // Made on the thread of run(), io_uring belongs to the thread that made it
        std::optional<UdpSocket> socket;
        SSL_CTX *tls = nullptr;
        std::array<uint8_t, 32> reset_secret{};
        std::unordered_map<std::string, Connection *> by_cid;
        std::map<Connection *, std::unique_ptr<Connection>> connections;
        std::unordered_map<uint64_t, std::pair<Connection *, int64_t>> sessions; // By id
        uint64_t next_session = 1;
        tsunagi::net::Address local;
        std::atomic<bool> stopped{false};
        std::optional<ansekai::core::ThreadPool> pool; // Calls of members use the database
        std::unordered_map<uint64_t, Connection *> by_id;
        uint64_t next_connection = 1;
    };
} // namespace ansekai::webtransport

namespace
{
    using ansekai::webtransport::Connection;
    using ansekai::webtransport::Session;
    using ansekai::webtransport::Stream;
    using ServerState = ansekai::webtransport::Server::State;

    void flush(Connection &connection);
    void drop(Connection &connection);

    void random_bytes(uint8_t *data, std::size_t size)
    {
        RAND_bytes(data, static_cast<int>(size));
    }

    void send_packet(ServerState &state, const tsunagi::net::Address &to, std::string_view packet)
    {
        auto buffer = state.loop->allocate(packet.size());

        if (buffer && buffer->append(packet))
        {
            state.socket->send_to(std::move(*buffer), to);
        }
    }

    // The SETTINGS of this server, nghttp3 can't write ones it doesn't know
    std::string control_bytes()
    {
        std::string body;

        for (const auto &[id, value] : kSettings)
        {
            put_varint(body, id);
            put_varint(body, value);
        }

        std::string out;

        put_varint(out, kStreamTypeControl);
        put_varint(out, kFrameSettings);
        put_varint(out, body.size());
        out += body;

        return out;
    }

    // A packet of a room for the player: the state and the pings may go as datagrams, the rest goes on the stream
    void deliver(Connection &connection, Session &session, std::string_view packet)
    {
        uint8_t kind = packet.empty() ? 0 : static_cast<uint8_t>(packet.front());

        if ((kind == ansekai::plugins::replica::kState || kind == ansekai::plugins::replica::kPing) && packet.size() <= kMaxDatagram)
        {
            std::string datagram;

            put_varint(datagram, static_cast<uint64_t>(session.connect_stream) / 4);
            datagram += packet;
            connection.datagrams.push_back(std::move(datagram));
            return;
        }

        std::string framed;

        put_varint(framed, packet.size());
        framed += packet;

        if (session.data_stream < 0)
        {
            session.waiting.push_back(std::move(framed));
            return;
        }

        Stream &stream = connection.streams[session.data_stream];

        if (stream.out.data.size() - stream.out.written + framed.size() > kMaxStreamBuffer)
        {
            connection.closing = true;
            return;
        }

        stream.out.data += framed;
    }

    void end_session(Connection &connection, int64_t connect_stream)
    {
        auto found = connection.sessions.find(connect_stream);

        if (found == connection.sessions.end())
        {
            return;
        }

        connection.server->sessions.erase(found->second.id);
        connection.sessions.erase(found);
    }

    void run_call(ServerState &state, uint64_t session_id);

    // A whole packet of a room from the player, the answer goes back on the stream
    // A call of the modules uses the database, it runs on the pool one at a time like on the WebSocket
    void take_room_packet(Connection &connection, Session &session, std::string_view packet)
    {
        if (session.module)
        {
            if (session.calls.size() >= 256)
            {
                connection.closing = true;
                return;
            }

            session.calls.emplace_back(packet);

            if (!session.busy)
            {
                run_call(*connection.server, session.id);
            }

            return;
        }

        std::string answer = ansekai::rooms::session_message(session.socket_game, session.channel, packet);

        if (!answer.empty())
        {
            deliver(connection, session, answer);
        }
    }

    Session *session_of(Connection &connection, int64_t connect_stream)
    {
        auto found = connection.sessions.find(connect_stream);

        return found != connection.sessions.end() ? &found->second : nullptr;
    }

    void take_webtransport_data(Connection &connection, int64_t stream_id, Stream &stream, std::string_view data)
    {
        Session *session = session_of(connection, stream.session);

        if (session == nullptr)
        {
            return;
        }

        // The first stream the player opens both ways carries what must arrive in both directions
        if (session->data_stream < 0 && (stream_id & 0x3) == 0)
        {
            session->data_stream = stream_id;

            for (std::string &waiting : session->waiting)
            {
                stream.out.data += waiting;
            }

            session->waiting.clear();
        }

        stream.in += data;

        if (stream.in.size() > kMaxRoomPacket * 2)
        {
            connection.closing = true;
            return;
        }

        std::size_t position = 0;

        for (;;)
        {
            std::size_t start = position;
            uint64_t size = 0;

            if (!take_varint(stream.in, position, size) || stream.in.size() - position < size)
            {
                position = start;
                break;
            }

            if (size > kMaxRoomPacket)
            {
                connection.closing = true;
                return;
            }

            take_room_packet(connection, *session, std::string_view(stream.in).substr(position, size));
            position += size;
        }

        stream.in.erase(0, position);
    }

    // The first bytes of a stream of the player tell if it belongs to HTTP/3 or to a session
    int take_stream_data(Connection &connection, int64_t stream_id, const uint8_t *data, std::size_t size, bool fin)
    {
        Stream &stream = connection.streams[stream_id];
        std::string_view bytes(reinterpret_cast<const char *>(data), size);

        if (stream.kind == Stream::Kind::Unknown)
        {
            stream.head.append(bytes);

            std::size_t position = 0;
            uint64_t type = 0;
            bool bidi = (stream_id & 0x2) == 0;

            if (!take_varint(stream.head, position, type))
            {
                ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
                ngtcp2_conn_extend_max_offset(connection.conn, size);
                return 0;
            }

            if ((bidi && type == kWebTransportBidi) || (!bidi && type == kStreamTypeWebTransport))
            {
                uint64_t session = 0;

                if (!take_varint(stream.head, position, session))
                {
                    ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
                    ngtcp2_conn_extend_max_offset(connection.conn, size);
                    return 0;
                }

                stream.kind = Stream::Kind::WebTransport;
                stream.session = static_cast<int64_t>(session);
                bytes = std::string_view(stream.head).substr(position);
                ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
                ngtcp2_conn_extend_max_offset(connection.conn, size);
                std::string rest(bytes);

                stream.head.clear();
                take_webtransport_data(connection, stream_id, stream, rest);
                return 0;
            }

            stream.kind = Stream::Kind::Http;

            // nghttp3 gets everything that came so far, it counts the bytes from the start of the stream
            std::string head = std::move(stream.head);
            nghttp3_ssize consumed = nghttp3_conn_read_stream2(connection.h3, stream_id, reinterpret_cast<const uint8_t *>(head.data()), head.size(), fin ? 1 : 0, now_ns());

            if (consumed < 0)
            {
                return NGTCP2_ERR_CALLBACK_FAILURE;
            }

            // What came before this call was already given back to flow control
            std::size_t earlier = head.size() - size;
            std::size_t now = static_cast<std::size_t>(consumed) > earlier ? static_cast<std::size_t>(consumed) - earlier : 0;

            ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, now);
            ngtcp2_conn_extend_max_offset(connection.conn, now);
            return 0;
        }

        if (stream.kind == Stream::Kind::Http)
        {
            nghttp3_ssize consumed = nghttp3_conn_read_stream2(connection.h3, stream_id, data, size, fin ? 1 : 0, now_ns());

            if (consumed < 0)
            {
                return NGTCP2_ERR_CALLBACK_FAILURE;
            }

            ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, static_cast<uint64_t>(consumed));
            ngtcp2_conn_extend_max_offset(connection.conn, static_cast<uint64_t>(consumed));
            return 0;
        }

        ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
        ngtcp2_conn_extend_max_offset(connection.conn, size);

        if (stream.kind == Stream::Kind::WebTransport)
        {
            take_webtransport_data(connection, stream_id, stream, bytes);
        }

        return 0;
    }

    // HTTP/3

    int h3_acked(nghttp3_conn *, int64_t, uint64_t, void *, void *)
    {
        return 0;
    }

    int h3_deferred_consume(nghttp3_conn *, int64_t stream_id, std::size_t consumed, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);

        ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, consumed);
        ngtcp2_conn_extend_max_offset(connection.conn, consumed);

        return 0;
    }

    int h3_recv_data(nghttp3_conn *, int64_t stream_id, const uint8_t *, std::size_t size, void *user_data, void *)
    {
        // Capsules of the session, like its close, the stream itself ending tells enough
        auto &connection = *static_cast<Connection *>(user_data);

        ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
        ngtcp2_conn_extend_max_offset(connection.conn, size);

        return 0;
    }

    int h3_recv_header(nghttp3_conn *, int64_t stream_id, int32_t, nghttp3_rcbuf *name, nghttp3_rcbuf *value, uint8_t, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);
        nghttp3_vec name_bytes = nghttp3_rcbuf_get_buf(name);
        nghttp3_vec value_bytes = nghttp3_rcbuf_get_buf(value);
        std::string_view key(reinterpret_cast<const char *>(name_bytes.base), name_bytes.len);
        std::string text(reinterpret_cast<const char *>(value_bytes.base), value_bytes.len);

        if (key == ":path")
        {
            connection.requests[stream_id] = std::move(text);
        }
        else if (key == ":protocol")
        {
            connection.protocols[stream_id] = std::move(text);
        }
        else if (key == ":method")
        {
            connection.methods[stream_id] = std::move(text);
        }

        return 0;
    }

    // The CONNECT stays open as long as the session, its body never comes
    nghttp3_ssize h3_never(nghttp3_conn *, int64_t, nghttp3_vec *, std::size_t, uint32_t *, void *, void *)
    {
        return NGHTTP3_ERR_WOULDBLOCK;
    }

    int respond(Connection &connection, int64_t stream_id, const char *status, bool session)
    {
        static constexpr std::string_view kDraft = "sec-webtransport-http3-draft";
        static constexpr std::string_view kDraftValue = "draft02";
        std::array<nghttp3_nv, 2> headers{{
            {reinterpret_cast<const uint8_t *>(":status"), reinterpret_cast<const uint8_t *>(status), 7, std::strlen(status), NGHTTP3_NV_FLAG_NONE},
            {reinterpret_cast<const uint8_t *>(kDraft.data()), reinterpret_cast<const uint8_t *>(kDraftValue.data()), kDraft.size(), kDraftValue.size(), NGHTTP3_NV_FLAG_NONE},
        }};
        nghttp3_data_reader reader{h3_never};

        return nghttp3_conn_submit_response(connection.h3, stream_id, headers.data(), session ? 2 : 1, session ? &reader : nullptr);
    }

    // A session for the modules shows the key of the game like a WebSocket does, finding it takes the database so it happens on the pool
    int accept_modules(Connection &connection, int64_t stream_id, std::string query)
    {
        ServerState &state = *connection.server;
        uint64_t connection_id = connection.id;
        std::string ip = connection.peer_ip;

        bool accepted = state.pool->submit([&state, connection_id, stream_id, query = std::move(query), ip]
        {
            ansekai::http::Request request;
            std::string game_id;

            request.method = "GET";
            request.path = ansekai::webtransport::kModulePath;
            request.query = query;
            request.secure = true;
            request.peer = ip;

            auto refused = ansekai::players::socket_accept(request, game_id);

            state.loop->post([&state, connection_id, stream_id, game_id, ip, status = refused.status]
            {
                auto found = state.by_id.find(connection_id);

                if (found == state.by_id.end())
                {
                    return;
                }

                Connection &connection = *found->second;

                if (status != 0)
                {
                    respond(connection, stream_id, status == 401 ? "401" : status == 403 ? "403" : "400", false);
                    flush(connection);
                    return;
                }

                uint64_t id = state.next_session++;
                Session &session = connection.sessions[stream_id];

                session.id = id;
                session.connect_stream = stream_id;
                session.socket_game = game_id;
                session.module = true;
                session.ip = ip;
                state.sessions[id] = {&connection, stream_id};

                // Changes of the Realtime Database come as text, they go on the stream like the answers
                session.channel = ansekai::realtime::hub().channel(game_id, [&state, id](const std::string &data, bool)
                {
                    state.loop->post([&state, id, data]
                    {
                        auto found = state.sessions.find(id);

                        if (found == state.sessions.end())
                        {
                            return;
                        }

                        auto [connection, stream] = found->second;

                        if (Session *session = session_of(*connection, stream); session != nullptr)
                        {
                            deliver(*connection, *session, data);
                            flush(*connection);
                        }
                    });
                });

                respond(connection, stream_id, "200", true);
                flush(connection);
            });
        });

        return accepted || respond(connection, stream_id, "503", false) == 0 ? 0 : NGHTTP3_ERR_CALLBACK_FAILURE;
    }

    // The next call of a session of the modules, its answer goes back on the stream and the one after it starts
    void run_call(ServerState &state, uint64_t session_id)
    {
        auto found = state.sessions.find(session_id);

        if (found == state.sessions.end())
        {
            return;
        }

        auto [connection, stream] = found->second;
        Session *session = session_of(*connection, stream);

        if (session == nullptr || session->calls.empty())
        {
            if (session != nullptr)
            {
                session->busy = false;
            }

            return;
        }

        session->busy = true;

        std::string call = std::move(session->calls.front());

        session->calls.pop_front();

        bool accepted = state.pool->submit([&state, session_id, game_id = session->socket_game, ip = session->ip, channel = session->channel, call = std::move(call)]
        {
            std::string answer = ansekai::players::socket_message(game_id, ip, channel, call, "webtransport");

            state.loop->post([&state, session_id, answer = std::move(answer)]
            {
                auto found = state.sessions.find(session_id);

                if (found == state.sessions.end())
                {
                    return;
                }

                auto [connection, stream] = found->second;

                if (Session *session = session_of(*connection, stream); session != nullptr)
                {
                    deliver(*connection, *session, answer);
                    flush(*connection);
                    run_call(state, session_id);
                }
            });
        });

        // A busy server drops the call like the WebSocket does, the client sees its timeout and tries again
        if (!accepted)
        {
            run_call(state, session_id);
        }
    }

    int h3_end_headers(nghttp3_conn *, int64_t stream_id, int, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);
        std::string path = connection.requests[stream_id];
        std::string protocol = connection.protocols[stream_id];
        std::string method = connection.methods[stream_id];

        connection.requests.erase(stream_id);
        connection.protocols.erase(stream_id);
        connection.methods.erase(stream_id);

        std::string query = path.find('?') == std::string::npos ? "" : path.substr(path.find('?') + 1);

        path = path.substr(0, path.find('?'));

        bool module = path == ansekai::webtransport::kModulePath;

        if (method != "CONNECT" || protocol != "webtransport" || (path != ansekai::webtransport::kPath && !module) || connection.sessions.size() >= kMaxSessions ||
            !connection.server->options.rooms)
        {
            return respond(connection, stream_id, "404", false) == 0 ? 0 : NGHTTP3_ERR_CALLBACK_FAILURE;
        }

        if (module)
        {
            return accept_modules(connection, stream_id, query);
        }

        // The ticket of the join is the same one a WebSocket shows
        ansekai::http::Request request;
        std::string socket_game;

        request.method = "GET";
        request.path = path;
        request.query = query;
        request.secure = true;

        auto refused = ansekai::rooms::socket_accept(request, socket_game);

        if (refused.status != 0)
        {
            return respond(connection, stream_id, refused.status == 401 ? "401" : "404", false) == 0 ? 0 : NGHTTP3_ERR_CALLBACK_FAILURE;
        }

        ServerState &state = *connection.server;
        uint64_t id = state.next_session++;
        Session &session = connection.sessions[stream_id];

        session.id = id;
        session.connect_stream = stream_id;
        session.socket_game = socket_game;
        state.sessions[id] = {&connection, stream_id};

        // A push of the room comes from any thread and goes to the loop of this server
        session.channel = ansekai::realtime::hub().channel(socket_game, [&state, id](const std::string &data, bool binary)
        {
            if (!binary)
            {
                return;
            }

            state.loop->post([&state, id, data]
            {
                auto found = state.sessions.find(id);

                if (found == state.sessions.end())
                {
                    return;
                }

                auto [connection, stream] = found->second;
                Session *session = session_of(*connection, stream);

                if (session != nullptr)
                {
                    deliver(*connection, *session, data);
                    flush(*connection);
                }
            });
        });

        return respond(connection, stream_id, "200", true) == 0 ? 0 : NGHTTP3_ERR_CALLBACK_FAILURE;
    }

    int h3_stream_close(nghttp3_conn *, int64_t stream_id, uint64_t, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);

        end_session(connection, stream_id);

        return 0;
    }

    void h3_rand(uint8_t *dest, std::size_t size)
    {
        random_bytes(dest, size);
    }

    // HTTP/3 starts when the first stream of the player needs it
    bool open_h3(Connection &connection)
    {
        if (connection.h3 != nullptr)
        {
            return true;
        }

        nghttp3_callbacks callbacks{};

        callbacks.acked_stream_data = h3_acked;
        callbacks.stream_close = h3_stream_close;
        callbacks.recv_data = h3_recv_data;
        callbacks.deferred_consume = h3_deferred_consume;
        callbacks.recv_header = h3_recv_header;
        callbacks.end_headers = h3_end_headers;
        callbacks.rand = h3_rand;

        nghttp3_settings settings;

        nghttp3_settings_default(&settings);
        settings.qpack_max_dtable_capacity = 0;
        settings.qpack_blocked_streams = 0;
        settings.enable_connect_protocol = 1;
        settings.h3_datagram = 1;

        if (nghttp3_conn_server_new(&connection.h3, &callbacks, &settings, nullptr, &connection) != 0)
        {
            return false;
        }

        int64_t control = -1;
        int64_t encoder = -1;
        int64_t decoder = -1;

        if (ngtcp2_conn_open_uni_stream(connection.conn, &control, nullptr) != 0 || ngtcp2_conn_open_uni_stream(connection.conn, &encoder, nullptr) != 0 ||
            ngtcp2_conn_open_uni_stream(connection.conn, &decoder, nullptr) != 0)
        {
            return false;
        }

        connection.control_stream = control;
        connection.streams[control].kind = Stream::Kind::Ignored;
        connection.streams[control].out.data = control_bytes();

        nghttp3_conn_set_max_client_streams_bidi(connection.h3, ngtcp2_conn_get_streams_bidi_left(connection.conn));

        return nghttp3_conn_bind_control_stream(connection.h3, kFakeControlStream) == 0 && nghttp3_conn_bind_qpack_streams(connection.h3, encoder, decoder) == 0;
    }

    // QUIC

    ngtcp2_conn *get_conn(ngtcp2_crypto_conn_ref *ref)
    {
        return static_cast<Connection *>(ref->user_data)->conn;
    }

    // A call of a member is the whole stream, its answer goes back with the end of the stream
    int take_peer_data(Connection &connection, int64_t stream_id, const uint8_t *data, std::size_t size, bool fin)
    {
        Stream &stream = connection.streams[stream_id];
        ServerState &state = *connection.server;

        stream.kind = Stream::Kind::Peer;
        stream.in.append(reinterpret_cast<const char *>(data), size);
        ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
        ngtcp2_conn_extend_max_offset(connection.conn, size);

        if (!fin)
        {
            return 0;
        }

        uint64_t id = connection.id;
        std::string ip = connection.peer_ip;
        bool accepted = state.pool->submit([&state, id, stream_id, request = std::move(stream.in), ip]
        {
            std::string answer = ansekai::network::peers::answer_request(*state.options.peers, request, ip);

            state.loop->post([&state, id, stream_id, answer = std::move(answer)]
            {
                auto found = state.by_id.find(id);

                if (found == state.by_id.end())
                {
                    return;
                }

                Stream &stream = found->second->streams[stream_id];

                stream.kind = Stream::Kind::Peer;
                stream.out.data += answer;
                stream.out.fin = true;
                flush(*found->second);
            });
        });

        if (!accepted)
        {
            stream.out.data = ansekai::network::peers::busy_answer();
            stream.out.fin = true;
        }

        return 0;
    }

    int quic_recv_stream_data(ngtcp2_conn *, uint32_t flags, int64_t stream_id, uint64_t, const uint8_t *data, std::size_t size, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);

        // The protocol the client asked for tells a member from a browser
        if (connection.peer < 0)
        {
            const unsigned char *alpn = nullptr;
            unsigned int alpn_size = 0;

            SSL_get0_alpn_selected(connection.ssl, &alpn, &alpn_size);
            connection.peer = std::string_view(reinterpret_cast<const char *>(alpn), alpn_size) == ansekai::network::quic::kAlpn ? 1 : 0;
        }

        if (connection.peer == 1)
        {
            return take_peer_data(connection, stream_id, data, size, (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0);
        }

        if (!open_h3(connection))
        {
            return NGTCP2_ERR_CALLBACK_FAILURE;
        }

        return take_stream_data(connection, stream_id, data, size, (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0);
    }

    int quic_acked(ngtcp2_conn *, int64_t stream_id, uint64_t offset, uint64_t length, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);
        auto found = connection.streams.find(stream_id);

        if (found != connection.streams.end() && found->second.kind != Stream::Kind::Http && found->second.kind != Stream::Kind::Unknown)
        {
            found->second.out.acked(offset, length);
            return 0;
        }

        if (connection.h3 != nullptr && nghttp3_conn_add_ack_offset(connection.h3, stream_id, length) != 0)
        {
            return NGTCP2_ERR_CALLBACK_FAILURE;
        }

        return 0;
    }

    int quic_stream_close(ngtcp2_conn *, uint32_t, int64_t stream_id, uint64_t rx_error, uint64_t, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);
        auto found = connection.streams.find(stream_id);

        // The stream of a session ending ends nothing, the CONNECT does
        if (found != connection.streams.end() && found->second.kind == Stream::Kind::WebTransport)
        {
            if (Session *session = session_of(connection, found->second.session); session != nullptr && session->data_stream == stream_id)
            {
                session->data_stream = -1;
            }

            connection.streams.erase(found);
            return 0;
        }

        connection.streams.erase(stream_id);

        if (connection.h3 != nullptr)
        {
            int result = nghttp3_conn_close_stream(connection.h3, stream_id, rx_error == 0 ? NGHTTP3_H3_NO_ERROR : rx_error);

            if (result != 0 && result != NGHTTP3_ERR_STREAM_NOT_FOUND)
            {
                return NGTCP2_ERR_CALLBACK_FAILURE;
            }
        }

        return 0;
    }

    int quic_stream_reset(ngtcp2_conn *, int64_t stream_id, uint64_t, uint64_t, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);

        if (connection.h3 != nullptr)
        {
            nghttp3_conn_shutdown_stream_read(connection.h3, stream_id);
        }

        return 0;
    }

    int quic_extend_max_stream_data(ngtcp2_conn *, int64_t stream_id, uint64_t, void *user_data, void *)
    {
        auto &connection = *static_cast<Connection *>(user_data);
        auto found = connection.streams.find(stream_id);

        if (found != connection.streams.end())
        {
            found->second.out.blocked = false;
        }

        if (connection.h3 != nullptr)
        {
            nghttp3_conn_unblock_stream(connection.h3, stream_id);
        }

        return 0;
    }

    int quic_extend_max_remote_bidi(ngtcp2_conn *, uint64_t max_streams, void *user_data)
    {
        auto &connection = *static_cast<Connection *>(user_data);

        if (connection.h3 != nullptr)
        {
            nghttp3_conn_set_max_client_streams_bidi(connection.h3, max_streams);
        }

        return 0;
    }

    int quic_recv_datagram(ngtcp2_conn *, uint32_t, const uint8_t *data, std::size_t size, void *user_data)
    {
        auto &connection = *static_cast<Connection *>(user_data);
        std::string_view bytes(reinterpret_cast<const char *>(data), size);
        std::size_t position = 0;
        uint64_t quarter = 0;

        if (!take_varint(bytes, position, quarter))
        {
            return 0;
        }

        if (Session *session = session_of(connection, static_cast<int64_t>(quarter * 4)); session != nullptr)
        {
            take_room_packet(connection, *session, bytes.substr(position));
        }

        return 0;
    }

    void quic_rand(uint8_t *dest, std::size_t size, const ngtcp2_rand_ctx *)
    {
        random_bytes(dest, size);
    }

    int quic_new_cid(ngtcp2_conn *, ngtcp2_cid *cid, ngtcp2_stateless_reset_token *token, std::size_t size, void *user_data)
    {
        auto &connection = *static_cast<Connection *>(user_data);

        random_bytes(cid->data, size);
        cid->datalen = size;

        if (ngtcp2_crypto_generate_stateless_reset_token(token->data, connection.server->reset_secret.data(), connection.server->reset_secret.size(), cid) != 0)
        {
            return NGTCP2_ERR_CALLBACK_FAILURE;
        }

        std::string key = cid_key(cid->data, cid->datalen);

        connection.server->by_cid[key] = &connection;
        connection.cids.push_back(std::move(key));

        return 0;
    }

    int quic_remove_cid(ngtcp2_conn *, const ngtcp2_cid *cid, void *user_data)
    {
        auto &connection = *static_cast<Connection *>(user_data);
        std::string key = cid_key(cid->data, cid->datalen);

        connection.server->by_cid.erase(key);
        std::erase(connection.cids, key);

        return 0;
    }

    ngtcp2_callbacks quic_callbacks()
    {
        ngtcp2_callbacks callbacks{};

        callbacks.recv_client_initial = ngtcp2_crypto_recv_client_initial_cb;
        callbacks.recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
        callbacks.encrypt = ngtcp2_crypto_encrypt_cb;
        callbacks.decrypt = ngtcp2_crypto_decrypt_cb;
        callbacks.hp_mask = ngtcp2_crypto_hp_mask_cb;
        callbacks.recv_stream_data = quic_recv_stream_data;
        callbacks.acked_stream_data_offset = quic_acked;
        callbacks.stream_close2 = quic_stream_close;
        callbacks.stream_reset = quic_stream_reset;
        callbacks.rand = quic_rand;
        callbacks.get_new_connection_id2 = quic_new_cid;
        callbacks.remove_connection_id = quic_remove_cid;
        callbacks.update_key = ngtcp2_crypto_update_key_cb;
        callbacks.extend_max_remote_streams_bidi = quic_extend_max_remote_bidi;
        callbacks.extend_max_stream_data = quic_extend_max_stream_data;
        callbacks.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
        callbacks.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
        callbacks.get_path_challenge_data2 = ngtcp2_crypto_get_path_challenge_data2_cb;
        callbacks.version_negotiation = ngtcp2_crypto_version_negotiation_cb;
        callbacks.recv_datagram = quic_recv_datagram;

        return callbacks;
    }

    ngtcp2_path path_of(Connection &connection)
    {
        return {{&connection.local_address.sa, connection.server->local.size()}, {&connection.remote_address.sa, connection.address.size()}, nullptr};
    }

    void arm_timer(Connection &connection)
    {
        ngtcp2_tstamp expiry = ngtcp2_conn_get_expiry(connection.conn);
        ngtcp2_tstamp now = now_ns();
        auto delay = std::chrono::nanoseconds(expiry > now ? expiry - now : 0);
        Connection *pointer = &connection;

        connection.timer->after(delay, [pointer]
        {
            int result = ngtcp2_conn_handle_expiry(pointer->conn, now_ns());

            if (result != 0)
            {
                drop(*pointer);
                return;
            }

            flush(*pointer);
        });
    }

    // Write what waits: HTTP/3 first, then the streams of sessions, then datagrams
    void flush(Connection &connection)
    {
        if (connection.draining)
        {
            return;
        }

        if (connection.closing)
        {
            std::array<uint8_t, kMaxPacket> packet{};
            ngtcp2_path path = path_of(connection);
            ngtcp2_pkt_info info{};

            ngtcp2_ccerr_set_application_error(&connection.error, NGHTTP3_H3_NO_ERROR, nullptr, 0);

            ngtcp2_ssize written = ngtcp2_conn_write_connection_close(connection.conn, &path, &info, packet.data(), packet.size(), &connection.error, now_ns());

            if (written > 0)
            {
                send_packet(*connection.server, connection.address, std::string_view(reinterpret_cast<const char *>(packet.data()), static_cast<std::size_t>(written)));
            }

            drop(connection);
            return;
        }

        std::array<uint8_t, kMaxPacket> packet{};
        ngtcp2_path path = path_of(connection);
        ngtcp2_tstamp now = now_ns();

        for (int rounds = 0; rounds < 1024; rounds++)
        {
            ngtcp2_pkt_info info{};
            int64_t stream_id = -1;
            int fin = 0;
            std::array<nghttp3_vec, 16> vecs{};
            nghttp3_ssize count = 0;
            bool own = false;

            if (connection.h3 != nullptr && ngtcp2_conn_get_max_data_left(connection.conn) > 0)
            {
                count = nghttp3_conn_writev_stream(connection.h3, &stream_id, &fin, vecs.data(), vecs.size());

                if (count < 0)
                {
                    drop(connection);
                    return;
                }

                // The SETTINGS of nghttp3 never leave, ours are on the real control stream
                if (stream_id == kFakeControlStream)
                {
                    std::size_t bytes = nghttp3_vec_len(vecs.data(), static_cast<std::size_t>(count));

                    nghttp3_conn_add_write_offset(connection.h3, stream_id, bytes);
                    nghttp3_conn_add_ack_offset(connection.h3, stream_id, bytes);
                    continue;
                }
            }

            if (stream_id < 0)
            {
                for (auto &[id, stream] : connection.streams)
                {
                    if (stream.kind != Stream::Kind::Http && !stream.out.blocked && stream.out.waiting())
                    {
                        stream_id = id;
                        own = true;
                        vecs[0] = {reinterpret_cast<uint8_t *>(stream.out.data.data() + stream.out.written), stream.out.data.size() - stream.out.written};
                        count = 1;
                        fin = stream.out.fin ? 1 : 0;
                        break;
                    }
                }
            }

            ngtcp2_ssize accepted = -1;
            ngtcp2_ssize written = 0;

            if (stream_id < 0 && !connection.datagrams.empty())
            {
                int got = 0;
                ngtcp2_vec vec{reinterpret_cast<uint8_t *>(connection.datagrams.front().data()), connection.datagrams.front().size()};

                written = ngtcp2_conn_writev_datagram(connection.conn, &path, &info, packet.data(), packet.size(), &got, NGTCP2_WRITE_DATAGRAM_FLAG_MORE, 0, &vec, 1, now);

                // A datagram that didn't fit this packet tries the next one, one that fits no packet is lost like any datagram may be
                if (got != 0 || written == NGTCP2_ERR_INVALID_ARGUMENT)
                {
                    connection.datagrams.pop_front();
                }

                if (written == NGTCP2_ERR_WRITE_MORE)
                {
                    continue;
                }

                if (written == NGTCP2_ERR_INVALID_ARGUMENT)
                {
                    continue;
                }
            }
            else
            {
                uint32_t flags = NGTCP2_WRITE_STREAM_FLAG_MORE | (fin ? NGTCP2_WRITE_STREAM_FLAG_FIN : 0);

                written = ngtcp2_conn_writev_stream(connection.conn, &path, &info, packet.data(), packet.size(), &accepted, flags, stream_id,
                                                    reinterpret_cast<const ngtcp2_vec *>(vecs.data()), static_cast<std::size_t>(count), now);
            }

            if (written < 0)
            {
                if (written == NGTCP2_ERR_STREAM_DATA_BLOCKED || written == NGTCP2_ERR_STREAM_SHUT_WR)
                {
                    if (own)
                    {
                        connection.streams[stream_id].out.blocked = true;
                    }
                    else if (connection.h3 != nullptr)
                    {
                        written == NGTCP2_ERR_STREAM_DATA_BLOCKED ? nghttp3_conn_block_stream(connection.h3, stream_id) : nghttp3_conn_shutdown_stream_write(connection.h3, stream_id);
                    }

                    continue;
                }

                if (written == NGTCP2_ERR_WRITE_MORE)
                {
                    if (accepted >= 0)
                    {
                        if (own)
                        {
                            Stream &stream = connection.streams[stream_id];

                            stream.out.written += static_cast<std::size_t>(accepted);
                            stream.out.fin_written = stream.out.fin && stream.out.written == stream.out.data.size();
                        }
                        else if (connection.h3 != nullptr)
                        {
                            nghttp3_conn_add_write_offset(connection.h3, stream_id, static_cast<std::size_t>(accepted));
                        }
                    }

                    continue;
                }

                drop(connection);
                return;
            }

            if (accepted >= 0 && stream_id >= 0)
            {
                if (own)
                {
                    Stream &stream = connection.streams[stream_id];

                    stream.out.written += static_cast<std::size_t>(accepted);
                    stream.out.fin_written = stream.out.fin && stream.out.written == stream.out.data.size();
                }
                else if (connection.h3 != nullptr)
                {
                    nghttp3_conn_add_write_offset(connection.h3, stream_id, static_cast<std::size_t>(accepted));
                }
            }

            if (written == 0)
            {
                break;
            }

            send_packet(*connection.server, connection.address, std::string_view(reinterpret_cast<const char *>(packet.data()), static_cast<std::size_t>(written)));
        }

        arm_timer(connection);
    }

    // Forget a connection, the player of its sessions leaves the room when its channel goes
    void drop(Connection &connection)
    {
        ServerState &state = *connection.server;
        auto found = state.connections.find(&connection);

        if (found == state.connections.end())
        {
            return;
        }

        // The loop may still run a callback of this connection, the object goes on the next turn
        std::unique_ptr<Connection> owned = std::move(found->second);

        state.connections.erase(found);

        state.by_id.erase(owned->id);

        for (const std::string &cid : owned->cids)
        {
            state.by_cid.erase(cid);
        }

        for (const auto &[stream, session] : owned->sessions)
        {
            state.sessions.erase(session.id);
        }

        owned->timer->stop();

        state.loop->post([connection = owned.release()]
        {
            if (connection->h3 != nullptr)
            {
                nghttp3_conn_del(connection->h3);
            }

            if (connection->conn != nullptr)
            {
                ngtcp2_conn_del(connection->conn);
            }

            if (connection->ssl != nullptr)
            {
                SSL_set_app_data(connection->ssl, nullptr);
                SSL_free(connection->ssl);
            }

            if (connection->crypto != nullptr)
            {
                ngtcp2_crypto_ossl_ctx_del(connection->crypto);
            }

            delete connection;
        });
    }

    void read_packet(Connection &connection, std::string_view data)
    {
        ngtcp2_path path = path_of(connection);
        ngtcp2_pkt_info info{};
        int result = ngtcp2_conn_read_pkt(connection.conn, &path, &info, reinterpret_cast<const uint8_t *>(data.data()), data.size(), now_ns());

        // The other side closed, the connection waits three PTOs for late packets and goes
        if (result == NGTCP2_ERR_DRAINING)
        {
            Connection *pointer = &connection;

            connection.draining = true;
            connection.timer->after(std::chrono::nanoseconds(ngtcp2_conn_get_pto(connection.conn) * 3), [pointer] { drop(*pointer); });
            return;
        }

        if (result != 0)
        {
            if (result == NGTCP2_ERR_DROP_CONN || result == NGTCP2_ERR_CRYPTO)
            {
                drop(connection);
                return;
            }

            ngtcp2_ccerr_set_liberr(&connection.error, result, nullptr, 0);
            connection.closing = true;
        }

        flush(connection);
    }

    void accept_connection(ServerState &state, std::string_view data, const tsunagi::net::Address &from)
    {
        ngtcp2_pkt_hd header{};

        if (ngtcp2_accept(&header, reinterpret_cast<const uint8_t *>(data.data()), data.size()) != 0)
        {
            return;
        }

        auto owned = std::make_unique<Connection>();
        Connection &connection = *owned;

        connection.server = &state;
        connection.peer = -1;
        connection.address = from;
        connection.peer_ip = from.ip();
        connection.id = state.next_connection++;
        state.by_id[connection.id] = &connection;
        connection.timer = std::make_unique<tsunagi::Timer>(*state.loop);
        std::memcpy(&connection.local_address, state.local.native(), state.local.size());
        std::memcpy(&connection.remote_address, from.native(), from.size());

        ngtcp2_cid scid;

        scid.datalen = kCidSize;
        random_bytes(scid.data, scid.datalen);

        ngtcp2_settings settings;

        ngtcp2_settings_default(&settings);
        settings.initial_ts = now_ns();
        settings.max_tx_udp_payload_size = kMaxPacket;

        ngtcp2_transport_params params;

        ngtcp2_transport_params_default(&params);
        params.initial_max_stream_data_bidi_local = kStreamWindow;
        params.initial_max_stream_data_bidi_remote = kStreamWindow;
        params.initial_max_stream_data_uni = kStreamWindow;
        params.initial_max_data = kConnectionWindow;
        params.initial_max_streams_bidi = kMaxStreams;
        params.initial_max_streams_uni = kMaxStreams;
        params.max_idle_timeout = static_cast<ngtcp2_duration>(std::chrono::duration_cast<std::chrono::nanoseconds>(kIdleTimeout).count());
        params.max_datagram_frame_size = 65535;
        params.original_dcid = header.dcid;
        params.original_dcid_present = 1;

        ngtcp2_callbacks callbacks = quic_callbacks();
        ngtcp2_path path = path_of(connection);

        if (ngtcp2_conn_server_new(&connection.conn, &header.scid, &scid, &path, header.version, &callbacks, &settings, &params, nullptr, &connection) != 0)
        {
            return;
        }

        connection.ref = {get_conn, &connection};
        connection.ssl = SSL_new(state.tls);

        if (connection.ssl == nullptr || ngtcp2_crypto_ossl_ctx_new(&connection.crypto, connection.ssl) != 0)
        {
            ngtcp2_conn_del(connection.conn);
            return;
        }

        SSL_set_app_data(connection.ssl, &connection.ref);
        SSL_set_accept_state(connection.ssl);
        ngtcp2_crypto_ossl_configure_server_session(connection.ssl);
        ngtcp2_conn_set_tls_native_handle(connection.conn, connection.crypto);

        // Packets that still carry the id the client picked find this connection too
        for (const ngtcp2_cid &cid : {scid, header.dcid})
        {
            std::string key = cid_key(cid.data, cid.datalen);

            state.by_cid[key] = &connection;
            connection.cids.push_back(std::move(key));
        }

        state.connections.emplace(&connection, std::move(owned));
        read_packet(connection, data);
    }

    void take_datagram(ServerState &state, std::string_view data, const tsunagi::net::Address &from)
    {
        ngtcp2_version_cid version{};
        int result = ngtcp2_pkt_decode_version_cid(&version, reinterpret_cast<const uint8_t *>(data.data()), data.size(), kCidSize);

        if (result == NGTCP2_ERR_VERSION_NEGOTIATION)
        {
            std::array<uint8_t, kMaxPacket> packet{};
            std::array<uint32_t, 2> versions{NGTCP2_PROTO_VER_V1, NGTCP2_PROTO_VER_V2};
            uint8_t unused = 0;

            random_bytes(&unused, 1);

            ngtcp2_ssize written = ngtcp2_pkt_write_version_negotiation(packet.data(), packet.size(), unused, version.scid, version.scidlen, version.dcid, version.dcidlen,
                                                                       versions.data(), versions.size());

            if (written > 0)
            {
                send_packet(state, from, std::string_view(reinterpret_cast<const char *>(packet.data()), static_cast<std::size_t>(written)));
            }

            return;
        }

        if (result != 0)
        {
            return;
        }

        auto found = state.by_cid.find(cid_key(version.dcid, version.dcidlen));

        if (found != state.by_cid.end())
        {
            read_packet(*found->second, data);
            return;
        }

        accept_connection(state, data, from);
    }

    int select_alpn(SSL *, const unsigned char **out, unsigned char *out_size, const unsigned char *in, unsigned int in_size, void *argument)
    {
        auto &options = *static_cast<const ansekai::webtransport::Options *>(argument);

        for (unsigned int index = 0; index < in_size;)
        {
            unsigned int size = in[index];

            if (index + 1 + size > in_size)
            {
                break;
            }

            std::string_view offered(reinterpret_cast<const char *>(in + index + 1), size);

            if ((offered == "h3" && options.rooms) || (offered == ansekai::network::quic::kAlpn && options.peers != nullptr))
            {
                *out = in + index + 1;
                *out_size = static_cast<unsigned char>(size);
                return SSL_TLSEXT_ERR_OK;
            }

            index += 1 + size;
        }

        return SSL_TLSEXT_ERR_ALERT_FATAL;
    }

    // A certificate for this run when there is none, members check each other with the key of gossip and not with it
    bool make_certificate(SSL_CTX *context)
    {
        if (context == nullptr)
        {
            return false;
        }

        EVP_PKEY *key = EVP_EC_gen("P-256");
        X509 *certificate = X509_new();
        bool made = key != nullptr && certificate != nullptr;

        if (made)
        {
            ASN1_INTEGER_set(X509_get_serialNumber(certificate), 1);
            X509_gmtime_adj(X509_getm_notBefore(certificate), -60);
            X509_gmtime_adj(X509_getm_notAfter(certificate), 60L * 60 * 24 * 14);
            X509_set_pubkey(certificate, key);
            X509_NAME_add_entry_by_txt(X509_get_subject_name(certificate), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *>("ansekai"), -1, -1, 0);
            X509_set_issuer_name(certificate, X509_get_subject_name(certificate));
            made = X509_sign(certificate, key, EVP_sha256()) > 0 && SSL_CTX_use_certificate(context, certificate) == 1 && SSL_CTX_use_PrivateKey(context, key) == 1;
        }

        X509_free(certificate);
        EVP_PKEY_free(key);

        return made;
    }

    // A browser pins a certificate by its hash only when it signed itself, is ECDSA and lives 14 days at most
    json certificate_hash(const std::string &file)
    {
        FILE *opened = std::fopen(file.c_str(), "r");

        if (opened == nullptr)
        {
            return nullptr;
        }

        X509 *certificate = PEM_read_X509(opened, nullptr, nullptr, nullptr);

        std::fclose(opened);

        if (certificate == nullptr)
        {
            return nullptr;
        }

        json hash = nullptr;
        EVP_PKEY *key = X509_get0_pubkey(certificate);
        int days = 0;
        int seconds = 0;
        bool self_signed = X509_NAME_cmp(X509_get_subject_name(certificate), X509_get_issuer_name(certificate)) == 0;

        if (key != nullptr && EVP_PKEY_base_id(key) == EVP_PKEY_EC && self_signed &&
            ASN1_TIME_diff(&days, &seconds, X509_get0_notBefore(certificate), X509_get0_notAfter(certificate)) == 1 && (days < 14 || (days == 14 && seconds == 0)))
        {
            unsigned char *der = nullptr;
            int size = i2d_X509(certificate, &der);

            if (size > 0)
            {
                hash = ansekai::auth::sha256_hex(std::string(reinterpret_cast<const char *>(der), static_cast<std::size_t>(size)));
                OPENSSL_free(der);
            }
        }

        X509_free(certificate);

        return hash;
    }
} // namespace

/**
 * Constructor
 */
Server::Server(Options options) : state_(std::make_unique<State>())
{
    state_->options = std::move(options);

    if (ngtcp2_crypto_ossl_init() != 0)
    {
        throw std::runtime_error("ngtcp2 can't use OpenSSL");
    }

    state_->tls = SSL_CTX_new(TLS_server_method());

    bool loaded = state_->options.certificate.empty() ? make_certificate(state_->tls)
                                                      : SSL_CTX_use_certificate_chain_file(state_->tls, state_->options.certificate.c_str()) == 1 &&
                                                            SSL_CTX_use_PrivateKey_file(state_->tls, state_->options.key.c_str(), SSL_FILETYPE_PEM) == 1;

    if (state_->tls == nullptr || SSL_CTX_set_min_proto_version(state_->tls, TLS1_3_VERSION) != 1 || !loaded)
    {
        throw std::runtime_error("the certificate of QUIC can't be loaded");
    }

    SSL_CTX_set_alpn_select_cb(state_->tls, select_alpn, &state_->options);

    // Calls of members and of the modules use the database
    state_->pool.emplace(8, 4096);
    random_bytes(state_->reset_secret.data(), state_->reset_secret.size());

    state_->local = tsunagi::net::Address(state_->options.address, state_->options.port);
}

Server::~Server()
{
    {
        std::scoped_lock lock(info_mutex);

        running_info = nullptr;
    }

    for (auto &[pointer, connection] : state_->connections)
    {
        if (connection->h3 != nullptr)
        {
            nghttp3_conn_del(connection->h3);
        }

        ngtcp2_conn_del(connection->conn);

        if (connection->ssl != nullptr)
        {
            SSL_set_app_data(connection->ssl, nullptr);
            SSL_free(connection->ssl);
        }

        ngtcp2_crypto_ossl_ctx_del(connection->crypto);
    }

    state_->connections.clear();
    SSL_CTX_free(state_->tls);
}

/**
 * Serve on the current thread
 */
void Server::run()
{
    State &state = *state_;

    state.loop.emplace(tsunagi::LoopOptions{.entries = 1024, .buffer_count = 1024, .buffer_size = 2048});
    state.socket.emplace(UdpSocket::bind(*state.loop, state.options.address, state.options.port));

    // Clients learn about this server only once it listens
    if (state.options.rooms)
    {
        std::scoped_lock lock(info_mutex);

        running_info = {{"port", state.options.port}, {"certificateHash", certificate_hash(state.options.certificate)}};
    }

    state.socket->on_recv([&state](tsunagi::net::udp::RecvResult packet)
    {
        if (packet && !packet->truncated)
        {
            take_datagram(state, packet->data.data(), packet->from);
        }
    });

    // A session whose room ended or that was kicked closes, like a WebSocket would
    tsunagi::Timer check(*state.loop);

    check.every(kCheckEvery, [&state]
    {
        if (state.stopped)
        {
            state.loop->stop();
            return;
        }

        std::vector<Connection *> ended;

        for (auto &[pointer, connection] : state.connections)
        {
            for (const auto &[stream, session] : connection->sessions)
            {
                if (session.module ? ansekai::players::clients_stopped(session.socket_game) : ansekai::rooms::socket_closed(session.socket_game))
                {
                    ended.push_back(pointer);
                    break;
                }
            }
        }

        for (Connection *connection : ended)
        {
            connection->closing = true;
            flush(*connection);
        }
    });

    state.loop->run();
}

void Server::stop()
{
    state_->stopped = true;
}

/**
 * What a client needs to reach this server
 */
json ansekai::webtransport::info()
{
    std::scoped_lock lock(info_mutex);

    return running_info;
}
