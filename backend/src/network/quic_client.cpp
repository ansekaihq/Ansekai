#include "ansekai/network/quic_client.hpp"

#include "ansekai/network/sockets.hpp"

#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_ossl.h>

#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include <arpa/inet.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <deque>
#include <future>
#include <map>
#include <mutex>
#include <thread>

/**
 * Usings
 */
using ansekai::network::peers::Missed;
using ansekai::network::quic::Client;

/**
 * Constants
 */
constexpr std::size_t kCidSize = 18;
constexpr std::size_t kMaxPacket = 1452;
constexpr std::size_t kMaxAnswer = 32 * 1024 * 1024;
constexpr uint64_t kWindow = 16 << 20;
constexpr std::chrono::seconds kIdleTimeout(30);
constexpr std::chrono::seconds kLookupTimeout(5);        // For the name server
constexpr std::chrono::milliseconds kLookupStep(50);     // How soon a client that is let go meanwhile notices

namespace
{
    using Promise = std::promise<std::expected<std::string, Missed>>;

    ngtcp2_tstamp now_ns()
    {
        return static_cast<ngtcp2_tstamp>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    void random_bytes(uint8_t *data, std::size_t size)
    {
        RAND_bytes(data, static_cast<int>(size));
    }

    SSL_CTX *client_context(bool verify)
    {
        static std::once_flag once;
        static SSL_CTX *checking = nullptr;
        static SSL_CTX *trusting = nullptr;

        std::call_once(once, []
        {
            ngtcp2_crypto_ossl_init();

            for (SSL_CTX **context : {&checking, &trusting})
            {
                *context = SSL_CTX_new(TLS_client_method());
                SSL_CTX_set_min_proto_version(*context, TLS1_3_VERSION);
            }

            SSL_CTX_set_default_verify_paths(checking);
            SSL_CTX_set_verify(checking, SSL_VERIFY_PEER, nullptr);
        });

        return verify ? checking : trusting;
    }
} // namespace

namespace ansekai::network::quic
{
    struct Call
    {
        std::shared_ptr<Promise> promise;
        std::string request;
        std::size_t written = 0;
        bool blocked = false; // The window of its stream is full until the other side opens it
        bool over = false;    // It has its answer or gets none; its request stays until the stream closes, a lost packet is sent again from it
        std::string answer;
    };

    struct Client::State
    {
        std::string host;
        uint16_t port = 0;
        bool verify = true;
        std::atomic<bool> alive{true};
        std::atomic<bool> full{false}; // The other side allows no more streams now, a build from before 1.19 never allows more than its first ones
        int fd = -1;
        int wake = -1;
        std::thread thread;
        std::mutex mutex;
        std::deque<Call> outbox; // Under the mutex, the thread of the connection takes them
        std::size_t outbox_bytes = 0;
        Client::Hello make_hello;
        std::string hello; // Made once the handshake is done, every call starts with it
        std::map<int64_t, Call> streams; // Only the thread touches these
        ngtcp2_conn *conn = nullptr;
        SSL *ssl = nullptr;
        ngtcp2_crypto_ossl_ctx *crypto = nullptr;
        ngtcp2_crypto_conn_ref ref{};
        sockaddr_storage local{};
        socklen_t local_size = 0;
        sockaddr_storage remote{};
        socklen_t remote_size = 0;
        bool ready = false;

        ~State()
        {
            if (conn != nullptr)
            {
                ngtcp2_conn_del(conn);
            }

            if (ssl != nullptr)
            {
                SSL_set_app_data(ssl, nullptr);
                SSL_free(ssl);
            }

            if (crypto != nullptr)
            {
                ngtcp2_crypto_ossl_ctx_del(crypto);
            }

            if (fd >= 0)
            {
                ::close(fd);
            }

            if (wake >= 0)
            {
                ::close(wake);
            }
        }
    };
} // namespace ansekai::network::quic

namespace
{
    using State = Client::State;
    using ansekai::network::quic::Call;

    ngtcp2_conn *get_conn(ngtcp2_crypto_conn_ref *ref)
    {
        return static_cast<State *>(ref->user_data)->conn;
    }

    // A call ends once, whatever comes on its stream after that
    void settle(Call &call, std::expected<std::string, Missed> answer)
    {
        if (!call.over)
        {
            call.over = true;
            call.promise->set_value(std::move(answer));
        }
    }

    int on_stream_data(ngtcp2_conn *conn, uint32_t flags, int64_t stream_id, uint64_t, const uint8_t *data, std::size_t size, void *user_data, void *)
    {
        auto &state = *static_cast<State *>(user_data);

        ngtcp2_conn_extend_max_stream_offset(conn, stream_id, size);
        ngtcp2_conn_extend_max_offset(conn, size);

        auto found = state.streams.find(stream_id);

        if (found == state.streams.end() || found->second.over)
        {
            return 0;
        }

        Call &call = found->second;

        if (size > kMaxAnswer - call.answer.size())
        {
            settle(call, std::unexpected(Missed::Unanswered));
            call.answer = {};

            // Nothing more of it is wanted, the member stops sending
            ngtcp2_conn_shutdown_stream(conn, 0, stream_id, 0);
            return 0;
        }

        call.answer.append(reinterpret_cast<const char *>(data), size);

        if ((flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0)
        {
            settle(call, std::move(call.answer));
        }

        return 0;
    }

    int on_stream_close(ngtcp2_conn *, uint32_t, int64_t stream_id, uint64_t, uint64_t, void *user_data, void *)
    {
        auto &state = *static_cast<State *>(user_data);

        if (auto found = state.streams.find(stream_id); found != state.streams.end())
        {
            settle(found->second, std::unexpected(Missed::Unanswered));
            state.streams.erase(found);
        }

        return 0;
    }

    int on_extend_max_stream_data(ngtcp2_conn *, int64_t stream_id, uint64_t, void *user_data, void *)
    {
        auto &state = *static_cast<State *>(user_data);

        if (auto found = state.streams.find(stream_id); found != state.streams.end())
        {
            found->second.blocked = false;
        }

        return 0;
    }

    int on_handshake_completed(ngtcp2_conn *, void *user_data)
    {
        static_cast<State *>(user_data)->ready = true;

        return 0;
    }

    void on_rand(uint8_t *dest, std::size_t size, const ngtcp2_rand_ctx *)
    {
        random_bytes(dest, size);
    }

    int on_new_cid(ngtcp2_conn *, ngtcp2_cid *cid, ngtcp2_stateless_reset_token *token, std::size_t size, void *)
    {
        random_bytes(cid->data, size);
        cid->datalen = size;
        random_bytes(token->data, sizeof(token->data));

        return 0;
    }

    bool connect_socket(State &state)
    {
        // The name server may take long, a client that is let go doesn't wait for it: who lets it go waits for this thread
        auto lookup = ansekai::network::sockets::lookup(state.host, state.port, SOCK_DGRAM);
        auto until = std::chrono::steady_clock::now() + kLookupTimeout;

        while (lookup.wait_for(kLookupStep) != std::future_status::ready)
        {
            if (!state.alive || std::chrono::steady_clock::now() >= until)
            {
                return false;
            }
        }

        for (const auto &address : lookup.get().value_or(std::vector<ansekai::network::sockets::Address>()))
        {
            state.fd = ::socket(address.value.ss_family, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);

            if (state.fd >= 0 && ::connect(state.fd, reinterpret_cast<const sockaddr *>(&address.value), address.size) != 0)
            {
                ::close(state.fd);
                state.fd = -1;
            }

            if (state.fd >= 0)
            {
                state.remote = address.value;
                state.remote_size = address.size;
                break;
            }
        }

        if (state.fd < 0)
        {
            return false;
        }

        state.local_size = sizeof(state.local);

        return ::getsockname(state.fd, reinterpret_cast<sockaddr *>(&state.local), &state.local_size) == 0;
    }

    ngtcp2_path path_of(State &state)
    {
        return {{reinterpret_cast<ngtcp2_sockaddr *>(&state.local), state.local_size}, {reinterpret_cast<ngtcp2_sockaddr *>(&state.remote), state.remote_size}, nullptr};
    }

    bool start(State &state)
    {
        if (!connect_socket(state))
        {
            return false;
        }

        ngtcp2_callbacks callbacks{};

        callbacks.client_initial = ngtcp2_crypto_client_initial_cb;
        callbacks.recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
        callbacks.encrypt = ngtcp2_crypto_encrypt_cb;
        callbacks.decrypt = ngtcp2_crypto_decrypt_cb;
        callbacks.hp_mask = ngtcp2_crypto_hp_mask_cb;
        callbacks.recv_retry = ngtcp2_crypto_recv_retry_cb;
        callbacks.update_key = ngtcp2_crypto_update_key_cb;
        callbacks.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
        callbacks.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
        callbacks.get_path_challenge_data2 = ngtcp2_crypto_get_path_challenge_data2_cb;
        callbacks.version_negotiation = ngtcp2_crypto_version_negotiation_cb;
        callbacks.rand = on_rand;
        callbacks.get_new_connection_id2 = on_new_cid;
        callbacks.recv_stream_data = on_stream_data;
        callbacks.stream_close2 = on_stream_close;
        callbacks.handshake_completed = on_handshake_completed;
        callbacks.extend_max_stream_data = on_extend_max_stream_data;

        ngtcp2_cid dcid;
        ngtcp2_cid scid;

        dcid.datalen = kCidSize;
        scid.datalen = kCidSize;
        random_bytes(dcid.data, kCidSize);
        random_bytes(scid.data, kCidSize);

        ngtcp2_settings settings;

        ngtcp2_settings_default(&settings);
        settings.initial_ts = now_ns();
        settings.max_tx_udp_payload_size = kMaxPacket;

        ngtcp2_transport_params params;

        ngtcp2_transport_params_default(&params);
        params.initial_max_stream_data_bidi_local = kWindow;
        params.initial_max_stream_data_bidi_remote = kWindow;
        params.initial_max_data = kWindow * 4;
        params.initial_max_streams_bidi = 0;
        params.initial_max_streams_uni = 0;
        params.max_idle_timeout = static_cast<ngtcp2_duration>(std::chrono::duration_cast<std::chrono::nanoseconds>(kIdleTimeout).count());

        ngtcp2_path path = path_of(state);

        if (ngtcp2_conn_client_new(&state.conn, &dcid, &scid, &path, NGTCP2_PROTO_VER_V1, &callbacks, &settings, &params, nullptr, &state) != 0)
        {
            return false;
        }

        state.ssl = SSL_new(client_context(state.verify));

        if (state.ssl == nullptr || ngtcp2_crypto_ossl_ctx_new(&state.crypto, state.ssl) != 0)
        {
            return false;
        }

        std::string alpn(1, static_cast<char>(ansekai::network::quic::kAlpn.size()));

        alpn += ansekai::network::quic::kAlpn;
        state.ref = {get_conn, &state};
        SSL_set_app_data(state.ssl, &state.ref);
        SSL_set_connect_state(state.ssl);
        SSL_set_alpn_protos(state.ssl, reinterpret_cast<const unsigned char *>(alpn.data()), static_cast<unsigned int>(alpn.size()));

        // A name is checked against the certificate, an address isn't sent as a name
        in6_addr address{};
        bool literal = inet_pton(AF_INET, state.host.c_str(), &address) == 1 || inet_pton(AF_INET6, state.host.c_str(), &address) == 1;

        if (!literal)
        {
            SSL_set_tlsext_host_name(state.ssl, state.host.c_str());
        }

        if (state.verify)
        {
            literal ? X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(state.ssl), state.host.c_str()) : SSL_set1_host(state.ssl, state.host.c_str());
        }

        ngtcp2_crypto_ossl_configure_client_session(state.ssl);
        ngtcp2_conn_set_tls_native_handle(state.conn, state.crypto);

        return true;
    }

    // Write what waits, the handshake first and then the calls on their streams
    bool flush(State &state)
    {
        std::array<uint8_t, kMaxPacket> packet{};
        ngtcp2_path path = path_of(state);
        ngtcp2_tstamp now = now_ns();

        for (int rounds = 0; rounds < 4096; rounds++)
        {
            int64_t stream_id = -1;
            Call *call = nullptr;

            for (auto &[id, item] : state.streams)
            {
                if (item.written < item.request.size() && !item.blocked)
                {
                    stream_id = id;
                    call = &item;
                    break;
                }
            }

            ngtcp2_vec vec{};
            ngtcp2_ssize accepted = -1;
            ngtcp2_pkt_info info{};
            uint32_t flags = NGTCP2_WRITE_STREAM_FLAG_MORE;

            if (call != nullptr)
            {
                vec = {reinterpret_cast<uint8_t *>(call->request.data() + call->written), call->request.size() - call->written};
                flags |= NGTCP2_WRITE_STREAM_FLAG_FIN;
            }

            ngtcp2_ssize written = ngtcp2_conn_writev_stream(state.conn, &path, &info, packet.data(), packet.size(), &accepted, flags, stream_id, call ? &vec : nullptr,
                                                            call ? 1 : 0, now);

            if (accepted >= 0 && call != nullptr)
            {
                call->written += static_cast<std::size_t>(accepted);
            }

            if (written == NGTCP2_ERR_WRITE_MORE)
            {
                continue;
            }

            if (written == NGTCP2_ERR_STREAM_DATA_BLOCKED || written == NGTCP2_ERR_STREAM_SHUT_WR)
            {
                // It goes on when the window grows
                if (call != nullptr)
                {
                    call->blocked = true;
                }

                continue;
            }

            if (written < 0)
            {
                return false;
            }

            if (written == 0)
            {
                return true;
            }

            ::send(state.fd, packet.data(), static_cast<std::size_t>(written), MSG_NOSIGNAL);
        }

        // So many rounds end in the middle of a packet maybe: it has to go before anything else is asked of the connection
        ngtcp2_pkt_info info{};
        ngtcp2_ssize last = ngtcp2_conn_writev_stream(state.conn, &path, &info, packet.data(), packet.size(), nullptr, NGTCP2_WRITE_STREAM_FLAG_NONE, -1, nullptr, 0, now);

        if (last > 0)
        {
            ::send(state.fd, packet.data(), static_cast<std::size_t>(last), MSG_NOSIGNAL);
        }

        return last >= 0;
    }

    // The secret only the two ends of this connection know, signed with the name of this server
    bool say_hello(State &state)
    {
        std::array<unsigned char, ansekai::network::quic::kSecretSize> secret{};

        if (SSL_export_keying_material(state.ssl, secret.data(), secret.size(), ansekai::network::quic::kSecretLabel.data(), ansekai::network::quic::kSecretLabel.size(), nullptr, 0, 0) != 1)
        {
            return false;
        }

        state.hello = state.make_hello ? state.make_hello(std::string_view(reinterpret_cast<const char *>(secret.data()), secret.size())) : "";

        return !state.hello.empty();
    }

    void fail_all(State &state)
    {
        state.alive = false;

        for (auto &[id, call] : state.streams)
        {
            settle(call, std::unexpected(Missed::Unanswered));
        }

        state.streams.clear();

        std::scoped_lock lock(state.mutex);

        for (Call &call : state.outbox)
        {
            settle(call, std::unexpected(Missed::Unsent));
        }

        state.outbox.clear();
        state.outbox_bytes = 0;
    }

    void run(const std::shared_ptr<State> &shared)
    {
        State &state = *shared;

        if (!start(state) || !flush(state))
        {
            fail_all(state);
            return;
        }

        std::array<uint8_t, 65536> buffer{};

        while (state.alive)
        {
            // Calls that came wait for the handshake and for streams the other side allows
            if (state.ready)
            {
                if (state.hello.empty() && !say_hello(state))
                {
                    break;
                }

                std::scoped_lock lock(state.mutex);

                while (!state.outbox.empty())
                {
                    int64_t stream_id = -1;

                    if (ngtcp2_conn_open_bidi_stream(state.conn, &stream_id, nullptr) != 0)
                    {
                        break;
                    }

                    Call &next = state.outbox.front();

                    state.outbox_bytes -= next.request.size();
                    next.request.insert(0, state.hello);
                    state.streams.emplace(stream_id, std::move(next));
                    state.outbox.pop_front();
                }

                state.full = ngtcp2_conn_get_streams_bidi_left(state.conn) == 0;
            }

            if (!flush(state))
            {
                break;
            }

            ngtcp2_tstamp expiry = ngtcp2_conn_get_expiry(state.conn);
            ngtcp2_tstamp now = now_ns();
            int wait = expiry <= now ? 0 : static_cast<int>(std::min<ngtcp2_tstamp>((expiry - now) / 1000000 + 1, 1000));
            std::array<pollfd, 2> fds{{{state.fd, POLLIN, 0}, {state.wake, POLLIN, 0}}};

            ::poll(fds.data(), fds.size(), wait);

            if ((fds[1].revents & POLLIN) != 0)
            {
                uint64_t count = 0;

                [[maybe_unused]] auto read = ::read(state.wake, &count, sizeof(count));
            }

            bool broken = false;

            for (;;)
            {
                ssize_t got = ::recv(state.fd, buffer.data(), buffer.size(), 0);

                if (got <= 0)
                {
                    break;
                }

                ngtcp2_path path = path_of(state);
                ngtcp2_pkt_info info{};

                if (ngtcp2_conn_read_pkt(state.conn, &path, &info, buffer.data(), static_cast<std::size_t>(got), now_ns()) != 0)
                {
                    broken = true;
                    break;
                }
            }

            if (broken || (ngtcp2_conn_get_expiry(state.conn) <= now_ns() && ngtcp2_conn_handle_expiry(state.conn, now_ns()) != 0))
            {
                break;
            }
        }

        fail_all(state);
    }
} // namespace

/**
 * Constructor
 */
Client::Client(std::string host, uint16_t port, bool verify, Hello hello) : state_(std::make_shared<State>())
{
    state_->make_hello = std::move(hello);
    state_->host = std::move(host);
    state_->port = port;
    state_->verify = verify;
    state_->wake = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    state_->thread = std::thread([state = state_] { run(state); });
}

Client::~Client()
{
    state_->alive = false;

    uint64_t one = 1;

    [[maybe_unused]] auto written = ::write(state_->wake, &one, sizeof(one));

    if (state_->thread.joinable())
    {
        state_->thread.join();
    }
}

bool Client::alive() const
{
    return state_->alive && !state_->full;
}

/**
 * Send a request on a stream of its own
 */
std::expected<std::string, Missed> Client::call(std::string request, std::chrono::milliseconds timeout)
{
    auto promise = std::make_shared<Promise>();
    auto future = promise->get_future();

    {
        std::scoped_lock lock(state_->mutex);

        if (!state_->alive || state_->outbox_bytes + request.size() > kMaxWaiting)
        {
            return std::unexpected(Missed::Unsent);
        }

        Call call;

        call.promise = promise;
        call.request = std::move(request);
        state_->outbox_bytes += call.request.size();
        state_->outbox.push_back(std::move(call));
    }

    uint64_t one = 1;

    [[maybe_unused]] auto written = ::write(state_->wake, &one, sizeof(one));

    if (future.wait_for(timeout) != std::future_status::ready)
    {
        std::scoped_lock lock(state_->mutex);
        auto waiting = std::ranges::find_if(state_->outbox, [&promise](const Call &call) { return call.promise == promise; });

        if (waiting == state_->outbox.end())
        {
            return std::unexpected(Missed::Unanswered);
        }

        // It still waited for the connection or for a stream: it must not leave later, whoever asked goes on without it
        state_->outbox_bytes -= waiting->request.size();
        state_->outbox.erase(waiting);

        return std::unexpected(Missed::Unsent);
    }

    return future.get();
}
