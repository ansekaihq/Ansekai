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
constexpr std::size_t kMaxCallBytes = 4 << 20;    // Calls of the modules that wait on one session, their count alone let a gigabyte wait
constexpr std::size_t kMaxRoomPacket = 64 * 1024;
constexpr std::size_t kMaxFileHead = 16 * 1024;     // The head of a file on a stream of its own, like a message of the WebSocket
constexpr std::size_t kFileAhead = 512 * 1024;      // Bytes of a download that wait for their acks, the next piece waits above this
constexpr uint64_t kMaxSessions = 4;
constexpr uint64_t kStreamWindow = 1 << 20;
constexpr uint64_t kConnectionWindow = 4 << 20;
constexpr uint64_t kMaxStreams = 64;
constexpr std::chrono::seconds kIdleTimeout(30);
constexpr std::size_t kMaxConnections = 20000;              // QUIC connections at once, a new one above this is left
constexpr std::size_t kRetryAbove = 64;                     // Handshakes at once above this, a new client proves its address with a Retry first
constexpr std::size_t kHandshakesPerAddress = 16;           // Handshakes of one address at once before it has to prove it
constexpr std::chrono::seconds kRetryTimeout(10);           // A Retry token works this long
constexpr std::size_t kMaxDatagrams = 256;                  // Datagrams that wait for room in a packet, the oldest go first: a datagram may be lost anyway
constexpr std::size_t kMaxPeerBuffer = 32 * 1024 * 1024;    // Bytes of calls of a member that wait on one connection, the calls over TCP stop at the same size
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
    // QUIC keeps pointers to what it sent and sends it again from there when a packet is lost, so bytes it has never move:
    // they sit in chunks that stay where they are, only the last chunk grows and only while QUIC has nothing of it
    struct Outgoing
    {
        std::deque<std::string> chunks;
        uint64_t base = 0;    // The stream offset of the first byte of the first chunk
        uint64_t size = 0;    // Bytes in the chunks
        uint64_t written = 0; // Bytes handed to QUIC, counted from base
        bool blocked = false;
        bool fin = false;
        bool fin_written = false;

        void append(std::string_view bytes)
        {
            if (bytes.empty())
            {
                return;
            }

            if (!chunks.empty() && written <= size - chunks.back().size())
            {
                chunks.back().append(bytes);
            }
            else
            {
                chunks.emplace_back(bytes);
            }

            size += bytes.size();
        }

        // Bytes that didn't go to QUIC yet
        uint64_t unsent() const
        {
            return size - written;
        }

        bool waiting() const
        {
            return written < size || (fin && !fin_written);
        }

        // The next bytes for QUIC, from one chunk
        std::string_view next() const
        {
            uint64_t skip = written;

            for (const std::string &chunk : chunks)
            {
                if (skip < chunk.size())
                {
                    return std::string_view(chunk).substr(skip);
                }

                skip -= chunk.size();
            }

            return {};
        }

        void wrote(std::size_t count)
        {
            written += count;
            fin_written = fin && written == size;
        }

        // QUIC acks from the start of the stream on, a chunk goes once all of it was acked
        void acked(uint64_t offset, uint64_t length)
        {
            uint64_t end = offset + length;

            while (!chunks.empty() && base + chunks.front().size() <= end && chunks.front().size() <= written)
            {
                uint64_t gone = chunks.front().size();

                base += gone;
                size -= gone;
                written -= gone;
                chunks.pop_front();
            }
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
        std::size_t waiting_bytes = 0;
        bool module = false;              // The calls of the modules like on the WebSocket, not a room
        std::string ip;
        bool busy = false;                // A call of the modules runs, the next ones wait like on the WebSocket
        std::deque<std::string> calls;
        std::size_t call_bytes = 0;       // What the calls that wait hold, a player that sends faster than they run is dropped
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
        std::string in;      // Packets of a room that aren't whole yet, or the head and bytes of a file
        int64_t session = -1;
        Outgoing out;        // Only streams this server writes itself

        // A file on a stream of its own: a zero byte, its head and its bytes, its flow control waits for the disk
        bool file = false;
        bool file_head = false; // The head came, what follows is bytes
        bool feeding = false;   // A call of the exchange didn't answer yet
        bool answering = false; // The head of the answer went out, the bytes of a download follow
        bool skip = false;      // The exchange wants no more bytes, they are thrown away
        uint64_t body_left = 0;
        uint64_t answer_left = 0;
        std::shared_ptr<ansekai::http::Exchange> exchange;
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
        std::size_t opening = 0;             // Sessions of the modules whose key the pool checks now, they count for the limit too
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
        bool handshaking = true;       // Counted among the handshakes of the server and of its address until it ends
        std::size_t peer_buffered = 0; // Bytes of calls of a member that wait for the end of their stream
    };

    struct Server::State
    {
        Options options;
        std::optional<tsunagi::Loop> loop; // Made on the thread of run(), io_uring belongs to the thread that made it
        std::optional<UdpSocket> socket;
        SSL_CTX *tls = nullptr;
        std::array<uint8_t, 32> reset_secret{};
        std::array<uint8_t, 32> retry_secret{};
        std::size_t handshaking = 0;
        std::unordered_map<std::string, std::size_t> handshakes_of; // By address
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

    // A packet of a room for the player: the state, the pings and the synced objects may go as datagrams, the rest goes on the stream
    void deliver(Connection &connection, Session &session, std::string_view packet)
    {
        uint8_t kind = packet.empty() ? 0 : static_cast<uint8_t>(packet.front());

        if ((kind == ansekai::plugins::replica::kState || kind == ansekai::plugins::replica::kPing || kind == ansekai::plugins::replica::kSync) && packet.size() <= kMaxDatagram)
        {
            std::string datagram;

            put_varint(datagram, static_cast<uint64_t>(session.connect_stream) / 4);
            datagram += packet;
            connection.datagrams.push_back(std::move(datagram));

            if (connection.datagrams.size() > kMaxDatagrams)
            {
                connection.datagrams.pop_front();
            }

            return;
        }

        std::string framed;

        put_varint(framed, packet.size());
        framed += packet;

        if (session.data_stream < 0)
        {
            session.waiting_bytes += framed.size();

            // A player that never opens its stream is dropped like one that doesn't read it
            if (session.waiting_bytes > kMaxStreamBuffer)
            {
                connection.closing = true;
                return;
            }

            session.waiting.push_back(std::move(framed));
            return;
        }

        Stream &stream = connection.streams[session.data_stream];

        if (stream.out.unsent() + framed.size() > kMaxStreamBuffer)
        {
            connection.closing = true;
            return;
        }

        stream.out.append(framed);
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
            if (session.calls.size() >= 256 || session.call_bytes + packet.size() > kMaxCallBytes)
            {
                connection.closing = true;
                return;
            }

            session.call_bytes += packet.size();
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

    // The stream of a file in a connection that may be gone by the time an exchange answers
    Stream *file_stream(ServerState &state, uint64_t connection_id, int64_t stream_id, Connection **connection)
    {
        auto found = state.by_id.find(connection_id);

        if (found == state.by_id.end())
        {
            return nullptr;
        }

        auto stream = found->second->streams.find(stream_id);

        if (stream == found->second->streams.end() || !stream->second.file)
        {
            return nullptr;
        }

        *connection = found->second;
        return &stream->second;
    }

    void pump_file(Connection &connection, int64_t stream_id);

    // The answer of the exchange: its head framed like a packet, then the bytes of a download, then the end of the stream
    void file_answer(Connection &connection, int64_t stream_id, const ansekai::http::Response &response)
    {
        Stream &stream = connection.streams[stream_id];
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

        json body = response.body.empty() ? json() : json::parse(response.body, nullptr, false);
        json head = {{"status", response.status}, {"headers", headers}, {"body", body.is_discarded() ? json() : body}};

        if (response.length)
        {
            head["length"] = *response.length;
        }

        std::string text = head.dump();

        std::string framed;

        put_varint(framed, text.size());
        framed += text;
        stream.out.append(framed);
        stream.feeding = false;

        if (response.length && *response.length > 0)
        {
            stream.answer_left = *response.length;
            stream.answering = true;
            pump_file(connection, stream_id);
        }
        else
        {
            stream.exchange.reset();
            stream.out.fin = true;
        }

        flush(connection);
    }

    // Bytes to the exchange as their room comes back to the player, then its answer, then the bytes of a download as the player acks them
    void pump_file(Connection &connection, int64_t stream_id)
    {
        Stream &stream = connection.streams[stream_id];
        ServerState &state = *connection.server;
        uint64_t connection_id = connection.id;

        if (!stream.exchange || stream.feeding)
        {
            return;
        }

        if (stream.answering)
        {
            if (stream.answer_left == 0)
            {
                stream.answering = false;
                stream.exchange.reset();
                stream.out.fin = true;
                return;
            }

            if (stream.out.size > kFileAhead)
            {
                return;
            }

            stream.feeding = true;
            stream.exchange->read([&state, connection_id, stream_id](std::string_view piece)
            {
                Connection *connection = nullptr;
                Stream *stream = file_stream(state, connection_id, stream_id, &connection);

                if (stream == nullptr)
                {
                    return;
                }

                // A shorter answer than its head said can only end with a reset of the stream
                if (piece.empty() || piece.size() > stream->answer_left)
                {
                    ngtcp2_conn_shutdown_stream(connection->conn, 0, stream_id, NGHTTP3_H3_INTERNAL_ERROR);
                    stream->exchange.reset();
                    flush(*connection);
                    return;
                }

                stream->feeding = false;
                stream->answer_left -= piece.size();
                stream->out.append(piece);
                pump_file(*connection, stream_id);
                flush(*connection);
            });

            return;
        }

        if (!stream.in.empty() && !stream.skip)
        {
            std::string piece = std::move(stream.in);

            stream.in.clear();
            stream.feeding = true;
            stream.exchange->write(piece, [&state, connection_id, stream_id, size = piece.size()](bool more)
            {
                Connection *connection = nullptr;
                Stream *stream = file_stream(state, connection_id, stream_id, &connection);

                if (stream == nullptr)
                {
                    return;
                }

                stream->feeding = false;
                ngtcp2_conn_extend_max_stream_offset(connection->conn, stream_id, size);

                // The rest of the bytes can't be taken, they are thrown away and the answer says why
                if (!more)
                {
                    stream->skip = true;
                    ngtcp2_conn_extend_max_stream_offset(connection->conn, stream_id, stream->in.size());
                    stream->in.clear();
                }

                pump_file(*connection, stream_id);
                flush(*connection);
            });

            return;
        }

        if (stream.body_left > 0 && !stream.skip)
        {
            return;
        }

        stream.feeding = true;
        stream.exchange->finish([&state, connection_id, stream_id](ansekai::http::Response response)
        {
            Connection *connection = nullptr;

            if (file_stream(state, connection_id, stream_id, &connection) != nullptr)
            {
                file_answer(*connection, stream_id, response);
            }
        });
    }

    // The head names the file, the route opens it on the pool while the first bytes wait
    void open_file(Connection &connection, int64_t stream_id, Stream &stream, std::string head)
    {
        ServerState &state = *connection.server;
        uint64_t connection_id = connection.id;

        stream.feeding = true;

        bool accepted = state.pool->submit([&state, connection_id, stream_id, head = std::move(head), ip = connection.peer_ip]
        {
            uint64_t size = 0;
            std::expected<std::shared_ptr<ansekai::http::Exchange>, ansekai::http::Response> opened = std::unexpected(ansekai::http::error_response(500, "internal_error"));

            try
            {
                opened = state.options.files(head, ip, true, {*state.loop, *state.pool}, size);
            }
            catch (const std::exception &error)
            {
                std::cerr << "file stream failed: " << error.what() << std::endl;
            }

            state.loop->post([&state, connection_id, stream_id, size, opened = std::move(opened)]() mutable
            {
                Connection *connection = nullptr;
                Stream *stream = file_stream(state, connection_id, stream_id, &connection);

                if (stream == nullptr)
                {
                    return;
                }

                stream->feeding = false;

                if (!opened)
                {
                    // The bytes that came or come are thrown away, the answer says why
                    stream->skip = true;
                    ngtcp2_conn_extend_max_stream_offset(connection->conn, stream_id, stream->in.size());
                    stream->in.clear();
                    file_answer(*connection, stream_id, opened.error());
                    return;
                }

                if (stream->in.size() > size)
                {
                    connection->closing = true;
                    flush(*connection);
                    return;
                }

                stream->exchange = std::move(*opened);
                stream->body_left = size - stream->in.size();
                pump_file(*connection, stream_id);
                flush(*connection);
            });
        });

        if (!accepted)
        {
            stream.feeding = false;
            stream.skip = true;

            // This runs inside a callback of ngtcp2 that reads a packet, a write of the same connection must wait for the next turn of the loop
            state.loop->post([&state, connection_id, stream_id]
            {
                Connection *connection = nullptr;

                if (file_stream(state, connection_id, stream_id, &connection) != nullptr)
                {
                    file_answer(*connection, stream_id, ansekai::http::busy_response());
                }
            });
        }
    }

    void take_file_data(Connection &connection, int64_t stream_id, Stream &stream, std::string_view data)
    {
        stream.file = true;

        if (stream.skip)
        {
            return;
        }

        if (!stream.file_head)
        {
            stream.in += data;

            std::size_t position = 1;
            uint64_t size = 0;

            if (stream.in.size() > kMaxFileHead + 16)
            {
                connection.closing = true;
                return;
            }

            if (!take_varint(stream.in, position, size) || stream.in.size() - position < size)
            {
                return;
            }

            std::string head = stream.in.substr(position, size);

            stream.in.erase(0, position + size);
            stream.file_head = true;

            // What came with the head was given back to flow control already, only bytes after this wait for the disk
            open_file(connection, stream_id, stream, std::move(head));
            return;
        }

        if (stream.exchange && data.size() > stream.body_left)
        {
            connection.closing = true;
            return;
        }

        if (stream.exchange)
        {
            stream.body_left -= data.size();
        }

        stream.in += data;
        pump_file(connection, stream_id);
    }

    void take_webtransport_data(Connection &connection, int64_t stream_id, Stream &stream, std::string_view data)
    {
        Session *session = session_of(connection, stream.session);

        if (session == nullptr)
        {
            return;
        }

        // A stream that starts with a zero byte carries one file, no packet of a session is empty
        if (stream.file || (session->module && connection.server->options.files && stream_id != session->data_stream && stream.in.empty() && (stream_id & 0x3) == 0 && !data.empty() && data.front() == 0))
        {
            take_file_data(connection, stream_id, stream, data);
            return;
        }

        // The first stream the player opens both ways carries what must arrive in both directions
        if (session->data_stream < 0 && (stream_id & 0x3) == 0)
        {
            session->data_stream = stream_id;

            for (std::string &waiting : session->waiting)
            {
                stream.out.append(waiting);
            }

            session->waiting.clear();
            session->waiting_bytes = 0;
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

        // The bytes of an upload give their room back only when the disk took them, so a fast player waits instead of filling the memory
        if (!stream.file || stream.skip || !stream.file_head)
        {
            ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
        }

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

        // The session is only made when the pool answers, CONNECTs that come before that count for the limit already
        connection.opening++;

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

                connection.opening -= std::min<std::size_t>(connection.opening, 1);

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

        if (!accepted)
        {
            connection.opening--;
        }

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
        session->call_bytes -= std::min(session->call_bytes, call.size());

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

        if (method != "CONNECT" || protocol != "webtransport" || (path != ansekai::webtransport::kPath && !module) || connection.sessions.size() + connection.opening >= kMaxSessions ||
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

        // A stream reset before its headers ended leaves them here, a connection would gather them for good
        connection.requests.erase(stream_id);
        connection.protocols.erase(stream_id);
        connection.methods.erase(stream_id);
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
        connection.streams[control].out.append(control_bytes());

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

        // The window opens as the bytes come, so the bytes that wait are counted here: a stranger on this port can't fill the memory
        if (connection.peer_buffered + size > kMaxPeerBuffer)
        {
            return NGTCP2_ERR_CALLBACK_FAILURE;
        }

        stream.kind = Stream::Kind::Peer;
        stream.in.append(reinterpret_cast<const char *>(data), size);
        connection.peer_buffered += size;
        ngtcp2_conn_extend_max_stream_offset(connection.conn, stream_id, size);
        ngtcp2_conn_extend_max_offset(connection.conn, size);

        if (!fin)
        {
            return 0;
        }

        uint64_t id = connection.id;
        std::string ip = connection.peer_ip;

        connection.peer_buffered -= stream.in.size();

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
                stream.out.append(answer);
                stream.out.fin = true;
                flush(*found->second);
            });
        });

        if (!accepted)
        {
            stream.out.append(ansekai::network::peers::busy_answer());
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

            // A download goes on as the player takes its bytes
            if (found->second.file && found->second.answering)
            {
                connection.server->loop->post([server = connection.server, id = connection.id, stream_id]
                {
                    Connection *connection = nullptr;

                    if (file_stream(*server, id, stream_id, &connection) != nullptr)
                    {
                        pump_file(*connection, stream_id);
                    }
                });
            }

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

        // A call of a member that ended before its end gives its bytes back to the connection
        if (found != connection.streams.end() && found->second.kind == Stream::Kind::Peer)
        {
            connection.peer_buffered -= std::min(connection.peer_buffered, found->second.in.size());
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

    // The handshake ended or the connection went: it no longer counts among the handshakes of the server and of its address
    void end_handshake(Connection &connection)
    {
        if (!connection.handshaking)
        {
            return;
        }

        ServerState &state = *connection.server;
        auto found = state.handshakes_of.find(connection.peer_ip);

        connection.handshaking = false;
        state.handshaking--;

        if (found != state.handshakes_of.end() && --found->second == 0)
        {
            state.handshakes_of.erase(found);
        }
    }

    int quic_handshake_completed(ngtcp2_conn *, void *user_data)
    {
        end_handshake(*static_cast<Connection *>(user_data));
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
        callbacks.handshake_completed = quic_handshake_completed;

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
                        std::string_view bytes = stream.out.next();

                        vecs[0] = {reinterpret_cast<uint8_t *>(const_cast<char *>(bytes.data())), bytes.size()};
                        count = 1;
                        fin = stream.out.fin && stream.out.written + bytes.size() == stream.out.size ? 1 : 0;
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

                            stream.out.wrote(static_cast<std::size_t>(accepted));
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

                    stream.out.wrote(static_cast<std::size_t>(accepted));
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

        end_handshake(connection);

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

    // The client proves its address before the server keeps anything of it: the Retry carries a token only that address can bring back
    void send_retry(ServerState &state, const ngtcp2_pkt_hd &header, const tsunagi::net::Address &from)
    {
        ngtcp2_cid scid;
        std::array<uint8_t, NGTCP2_CRYPTO_MAX_RETRY_TOKENLEN2> token{};
        std::array<uint8_t, kMaxPacket> packet{};

        scid.datalen = kCidSize;
        random_bytes(scid.data, scid.datalen);

        ngtcp2_ssize size = ngtcp2_crypto_generate_retry_token2(token.data(), state.retry_secret.data(), state.retry_secret.size(), header.version,
                                                                reinterpret_cast<const ngtcp2_sockaddr *>(from.native()), from.size(), &scid, &header.dcid, now_ns());

        if (size < 0)
        {
            return;
        }

        ngtcp2_ssize written = ngtcp2_crypto_write_retry(packet.data(), packet.size(), header.version, &header.scid, &scid, &header.dcid, token.data(),
                                                         static_cast<std::size_t>(size));

        if (written > 0)
        {
            send_packet(state, from, std::string_view(reinterpret_cast<const char *>(packet.data()), static_cast<std::size_t>(written)));
        }
    }

    void accept_connection(ServerState &state, std::string_view data, const tsunagi::net::Address &from)
    {
        ngtcp2_pkt_hd header{};

        if (ngtcp2_accept(&header, reinterpret_cast<const uint8_t *>(data.data()), data.size()) != 0 || state.connections.size() >= kMaxConnections)
        {
            return;
        }

        // A flood of handshakes, of the internet or of one address, costs a Retry each: a forged address never brings its token back,
        // and the server keeps nothing for it meanwhile
        std::string ip = from.ip();
        auto of_address = state.handshakes_of.find(ip);
        ngtcp2_cid original = header.dcid;
        bool proven = false;

        if (header.tokenlen > 0 && header.token[0] == NGTCP2_CRYPTO_TOKEN_MAGIC_RETRY2)
        {
            auto timeout = static_cast<ngtcp2_duration>(std::chrono::duration_cast<std::chrono::nanoseconds>(kRetryTimeout).count());

            if (ngtcp2_crypto_verify_retry_token2(&original, header.token, header.tokenlen, state.retry_secret.data(), state.retry_secret.size(), header.version,
                                                  reinterpret_cast<const ngtcp2_sockaddr *>(from.native()), from.size(), &header.dcid, timeout, now_ns()) != 0)
            {
                return;
            }

            proven = true;
        }
        else if (state.handshaking >= kRetryAbove || (of_address != state.handshakes_of.end() && of_address->second >= kHandshakesPerAddress))
        {
            send_retry(state, header, from);
            return;
        }

        auto owned = std::make_unique<Connection>();
        Connection &connection = *owned;

        connection.server = &state;
        connection.peer = -1;
        connection.address = from;
        connection.peer_ip = ip;
        connection.id = state.next_connection++;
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
        params.original_dcid = original;
        params.original_dcid_present = 1;

        if (proven)
        {
            params.retry_scid = header.dcid;
            params.retry_scid_present = 1;
            settings.token = header.token;
            settings.tokenlen = header.tokenlen;
            settings.token_type = NGTCP2_TOKEN_TYPE_RETRY;
        }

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

        // Known by its id only once it is whole, a connection that failed above went away with its object
        state.by_id[connection.id] = &connection;
        state.handshaking++;
        state.handshakes_of[ip]++;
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
            // A name of its own, OpenSSL 4 gives the name of a certificate only to read
            X509_NAME *name = X509_NAME_new();

            X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *>("ansekai"), -1, -1, 0);
            X509_set_subject_name(certificate, name);
            X509_set_issuer_name(certificate, name);
            X509_NAME_free(name);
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
    random_bytes(state_->retry_secret.data(), state_->retry_secret.size());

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
