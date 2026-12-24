#include "ansekai/network/peers.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/http/request.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/http/server.hpp"
#include "ansekai/link/cipher.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/quic_client.hpp"
#include "ansekai/network/sockets.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/webtransport/server.hpp"

#include "tsunagi/tsunagi.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

/**
 * Usings
 */
using ansekai::network::peers::Answer;
using ansekai::network::peers::Counts;
using ansekai::network::peers::Headers;
using ansekai::network::peers::Missed;
using ansekai::network::peers::Transport;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::string_view kMagic = "AKP1";       // The hello of a member from before member keys, only the key of gossip
constexpr std::string_view kSignedMagic = "AKP2"; // Both sides sign with the keys of their members and agree on a key of their own
constexpr std::size_t kNonceSize = 16;
constexpr std::size_t kMacSize = 32;
constexpr std::size_t kExchangeSize = 64;  // An X25519 public key as hex
constexpr std::size_t kSignatureSize = 128; // Ed25519 as hex
constexpr std::size_t kMaxFrame = 32 * 1024 * 1024;      // A call carries what an HTTP call would, files of the panel included
constexpr int64_t kHandshakeLife = 60;                     // Seconds, like a signed call over HTTP
constexpr std::chrono::seconds kConnectTimeout(3);
constexpr std::chrono::seconds kRestAfterFailure(10);      // A member that couldn't be reached gets HTTP for a while
constexpr int kNamedFormat = 3;                            // Members of this format say who they are first on a QUIC connection
constexpr unsigned kServerThreads = 8;
constexpr std::chrono::seconds kHelloLife(5);              // A member says hello at once, a connection that doesn't is closed
constexpr std::size_t kMaxStrangers = 256;                 // Connections that haven't said hello yet, more are closed as they come
constexpr std::size_t kMaxOfMember = 16;                   // Connections of one member, it needs one and a second while two calls open it at once
constexpr std::size_t kMaxUnread = 2 * kMaxFrame;          // Answers a member doesn't read, past them its connection closes
constexpr std::size_t kServerQueue = 4096;
constexpr unsigned kThreadsOfMember = 6; // Slow calls of one member leave the others some

namespace
{
    std::atomic<int> current_transport{static_cast<int>(Transport::Tcp)};

    struct Counter
    {
        std::atomic<int64_t> calls{0};
        std::atomic<int64_t> fell_back{0};
        std::atomic<int64_t> micros{0};
    };

    std::array<Counter, 3> counters;

    void put_u32(std::string &out, uint32_t value)
    {
        for (int shift = 24; shift >= 0; shift -= 8)
        {
            out.push_back(static_cast<char>((value >> shift) & 0xff));
        }
    }

    bool take_u32(std::string_view data, std::size_t &position, uint32_t &value)
    {
        if (data.size() - position < 4)
        {
            return false;
        }

        value = 0;

        for (int index = 0; index < 4; index++)
        {
            value = (value << 8) | static_cast<uint8_t>(data[position++]);
        }

        return true;
    }

    void put_text(std::string &out, std::string_view text)
    {
        put_u32(out, static_cast<uint32_t>(text.size()));
        out += text;
    }

    bool take_text(std::string_view data, std::size_t &position, std::string &text)
    {
        uint32_t size = 0;

        if (!take_u32(data, position, size) || data.size() - position < size)
        {
            return false;
        }

        text.assign(data.substr(position, size));
        position += size;

        return true;
    }

    // What a key of gossip in hex makes for one direction of one connection
    std::string direction_key(std::string_view gossip_key, std::string_view label, std::string_view nonces)
    {
        std::string hex = ansekai::auth::hmac_sha256_hex(gossip_key, std::string(label) + std::string(nonces));
        std::string key;

        for (std::size_t index = 0; index + 1 < hex.size(); index += 2)
        {
            key.push_back(static_cast<char>(std::stoi(hex.substr(index, 2), nullptr, 16)));
        }

        return key;
    }

    std::string nonce_of(uint64_t counter)
    {
        std::string nonce(ansekai::link::kNonceSize, '\0');

        for (int index = 0; index < 8; index++)
        {
            nonce[ansekai::link::kNonceSize - 1 - index] = static_cast<char>((counter >> (index * 8)) & 0xff);
        }

        return nonce;
    }

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string hello_mac(std::string_view key, std::string_view name, int64_t time, std::string_view nonce)
    {
        return ansekai::auth::hmac_sha256_hex(key, "peer-hello\n" + std::string(name) + "\n" + std::to_string(time) + "\n" + std::string(nonce));
    }

    std::string welcome_mac(std::string_view key, std::string_view client_nonce, std::string_view server_nonce)
    {
        return ansekai::auth::hmac_sha256_hex(key, "peer-welcome\n" + std::string(client_nonce) + std::string(server_nonce));
    }

    // What the member that calls signs: who it is, when, and its half of the exchange
    std::string signed_hello(std::string_view network, std::string_view name, int64_t time, std::string_view nonce, std::string_view exchange)
    {
        return "peer-hello-2\n" + std::string(network) + "\n" + std::string(name) + "\n" + std::to_string(time) + "\n" + std::string(nonce) + "\n" + std::string(exchange);
    }

    // What the member that answers signs: both halves, so nobody in between can put its own in
    std::string signed_welcome(std::string_view network, std::string_view name, std::string_view client_nonce, std::string_view server_nonce, std::string_view client_exchange,
                               std::string_view server_exchange)
    {
        return "peer-welcome-2\n" + std::string(network) + "\n" + std::string(name) + "\n" + std::string(client_nonce) + std::string(server_nonce) + "\n" +
               std::string(client_exchange) + "\n" + std::string(server_exchange);
    }

    // The key a member signs with as gossip knows it, the loop of the server doesn't wait for the database
    std::string known_key(const std::string &member)
    {
        auto health = ansekai::network::gossip::health();
        auto found = health.find(member);

        return found != health.end() ? found->second.key : "";
    }

    // Where a member takes calls of members, the host of its name and the port gossip heard from it
    std::optional<std::pair<std::string, uint16_t>> peer_address(const std::string &member, ansekai::network::peers::Transport transport)
    {
        auto health = ansekai::network::gossip::health();
        auto found = health.find(member);

        if (found == health.end() || found->second.peer == 0 || found->second.status == "dead")
        {
            return std::nullopt;
        }

        // A build from before members said over QUIC who they are never answers a call that begins with it
        if (transport == ansekai::network::peers::Transport::Quic && found->second.newest < kNamedFormat)
        {
            return std::nullopt;
        }

        std::string_view name = member;

        if (std::size_t scheme = name.find("://"); scheme != std::string_view::npos)
        {
            name.remove_prefix(scheme + 3);
        }

        name = name.substr(0, name.find('/'));

        std::string host;

        if (name.starts_with('['))
        {
            host = std::string(name.substr(1, name.find(']') - 1));
        }
        else
        {
            host = std::string(name.substr(0, name.find(':')));
        }

        return std::pair{host, found->second.peer};
    }
} // namespace

namespace ansekai::network::peers
{
    // A request as it travels between members, the same on TCP and on QUIC
    std::string encode_request(std::string_view method, std::string_view target, const Headers &headers, std::string_view body, std::string_view content_type)
    {
        std::string out;

        put_text(out, method);
        put_text(out, target);
        put_text(out, content_type);
        put_u32(out, static_cast<uint32_t>(headers.size()));

        for (const auto &[name, value] : headers)
        {
            put_text(out, name);
            put_text(out, value);
        }

        put_text(out, body);

        return out;
    }

    std::string encode_answer(const http::Response &response)
    {
        std::string out;

        put_u32(out, static_cast<uint32_t>(response.status));
        put_text(out, response.content_type);
        put_text(out, response.body);

        return out;
    }

    std::optional<Answer> decode_answer(std::string_view data)
    {
        Answer answer;
        std::size_t position = 0;
        uint32_t status = 0;

        if (!take_u32(data, position, status) || !take_text(data, position, answer.content_type) || !take_text(data, position, answer.body))
        {
            return std::nullopt;
        }

        answer.status = status;

        return answer;
    }

    // A call as the member wrote it, the request reads from its texts
    struct Taken
    {
        std::string method;
        std::string target;
        std::string body;
        std::vector<std::pair<std::string, std::string>> headers;
        http::Request request;
    };

    // Read the bytes of a call, false when they are none
    bool take_request(std::string_view data, const std::string &peer, Taken &taken)
    {
        std::size_t position = 0;
        std::string content_type;
        uint32_t count = 0;

        if (!take_text(data, position, taken.method) || !take_text(data, position, taken.target) || !take_text(data, position, content_type) || !take_u32(data, position, count) ||
            count > 64)
        {
            return false;
        }

        for (uint32_t index = 0; index < count; index++)
        {
            std::string name;
            std::string value;

            if (!take_text(data, position, name) || !take_text(data, position, value))
            {
                return false;
            }

            taken.headers.emplace_back(std::move(name), std::move(value));
        }

        if (!take_text(data, position, taken.body))
        {
            return false;
        }

        taken.headers.emplace_back("Content-Type", content_type);
        taken.headers.emplace_back("Content-Length", std::to_string(taken.body.size()));

        http::Request &request = taken.request;
        std::string_view view = taken.target;

        request.method = taken.method;
        request.path = view.substr(0, view.find('?'));
        request.query = view.find('?') == std::string_view::npos ? std::string_view() : view.substr(view.find('?') + 1);
        request.body = taken.body;
        request.secure = true; // It came sealed with the key of gossip or over QUIC
        request.peer = peer;

        for (const auto &[name, value] : taken.headers)
        {
            request.headers.emplace_back(name, value);
        }

        return true;
    }

    // Run a request of a member like the HTTP server would, a streaming route goes back to HTTP
    http::Response run_request(const http::Router &router, const http::Request &request)
    {
        const http::Route *route = router.find(request);

        if (route != nullptr && route->mode == http::RouteMode::Stream)
        {
            return http::error_response(501, "peer_unsupported");
        }

        return router.handle(request);
    }
} // namespace ansekai::network::peers

namespace
{
    namespace sockets = ansekai::network::sockets;

    using ansekai::network::peers::decode_answer;
    using ansekai::network::peers::encode_answer;
    using ansekai::network::peers::encode_request;
    using ansekai::network::peers::run_request;
    using ansekai::network::peers::Taken;
    using ansekai::network::peers::take_request;

    // One TCP connection to a member, calls from any thread share it and a thread reads the answers
    class TcpLink
    {
    public:
        TcpLink(std::string member, std::string host, uint16_t port) : member_(std::move(member)), host_(std::move(host)), port_(port)
        {
        }

        ~TcpLink()
        {
            close();

            if (reader_.joinable())
            {
                reader_.join();
            }

            // Only here: a thread that still writes holds the link, and the number of a closed socket may be of another one by then
            if (fd_ >= 0)
            {
                ::close(fd_);
            }
        }

        // The other side has until then for the whole hello, one byte at a time doesn't make it longer
        bool open(Clock::time_point until)
        {
            auto settings = ansekai::site::settings();

            if (settings->gossip_key.empty())
            {
                return false;
            }

            until = std::min(until, Clock::now() + kConnectTimeout);
            fd_ = sockets::connect(host_, port_, until);

            if (fd_ < 0)
            {
                return false;
            }

            // Both members have keys: each signs its half of an exchange, the key of the connection needs that exchange and the key of gossip,
            // so a member can't stand in for another or read what two others say, and a stranger has nothing without the key of gossip
            // A member from before member keys still gets the hello that only proves the key of gossip
            std::string client_nonce = ansekai::auth::random_token(kNonceSize / 2);
            int64_t time = now_seconds();
            std::string other = known_key(member_);
            bool signs = !settings->member_private.empty() && !other.empty() &&
                         ansekai::network::certificate_key(ansekai::core::parse_json(settings->certificate)) == settings->member_public;
            auto exchange = signs ? ansekai::auth::exchange_keys() : ansekai::auth::SigningKeys{};

            // Without keys on both sides the call takes HTTP, signed there, once nobody reads the hello of the key of gossip alone
            if (!signs && !ansekai::network::protocol::readable(1))
            {
                return false;
            }

            std::string hello(signs ? kSignedMagic : kMagic);

            hello.push_back(static_cast<char>(settings->node_name.size()));
            hello += settings->node_name;
            put_u32(hello, static_cast<uint32_t>(time >> 32));
            put_u32(hello, static_cast<uint32_t>(time));
            hello += client_nonce;
            hello += signs ? exchange.public_key + ansekai::auth::sign(settings->member_private, signed_hello(settings->network_id, settings->node_name, time, client_nonce,
                                                                                                             exchange.public_key))
                           : hello_mac(settings->gossip_key, settings->node_name, time, client_nonce);

            std::string welcome(kMagic.size() + kNonceSize + (signs ? kExchangeSize + kSignatureSize : kMacSize * 2), '\0');

            if (settings->node_name.size() > 255 || !sockets::write_all(fd_, hello, until) || !sockets::read_all(fd_, welcome.data(), welcome.size(), until) ||
                !welcome.starts_with(signs ? kSignedMagic : kMagic))
            {
                close();
                return false;
            }

            std::string server_nonce = welcome.substr(kMagic.size(), kNonceSize);

            if (signs)
            {
                std::string server_exchange = welcome.substr(kMagic.size() + kNonceSize, kExchangeSize);
                std::string secret = ansekai::auth::exchange_secret(exchange.private_key, server_exchange);

                if (secret.empty() || !ansekai::auth::verify_signature(other, signed_welcome(settings->network_id, member_, client_nonce, server_nonce, exchange.public_key, server_exchange),
                                                                       welcome.substr(kMagic.size() + kNonceSize + kExchangeSize)))
                {
                    close();
                    return false;
                }

                send_key_ = direction_key(settings->gossip_key, "peer-request", client_nonce + server_nonce + secret);
                receive_key_ = direction_key(settings->gossip_key, "peer-answer", client_nonce + server_nonce + secret);
            }
            else
            {
                if (!ansekai::auth::same_text(welcome.substr(kMagic.size() + kNonceSize), welcome_mac(settings->gossip_key, client_nonce, server_nonce)))
                {
                    close();
                    return false;
                }

                send_key_ = direction_key(settings->gossip_key, "peer-request", client_nonce + server_nonce);
                receive_key_ = direction_key(settings->gossip_key, "peer-answer", client_nonce + server_nonce);
            }

            open_ = true;
            reader_ = std::thread([this] { read_answers(); });

            return true;
        }

        bool alive() const
        {
            return open_;
        }

        std::expected<Answer, Missed> call(std::string_view request, Clock::time_point until)
        {
            auto promise = std::make_shared<std::promise<std::optional<Answer>>>();
            auto future = promise->get_future();
            uint32_t id = 0;

            {
                // One call writes at a time and in the order of the counter. A member that stops reading holds up who writes, the ones behind it
                // wait only as long as their own call may take, and the answers go on meanwhile
                std::unique_lock writing(writing_, until);

                if (!writing.owns_lock())
                {
                    return std::unexpected(Missed::Unsent);
                }

                {
                    std::scoped_lock lock(mutex_);

                    if (!open_)
                    {
                        return std::unexpected(Missed::Unsent);
                    }

                    id = next_id_++;
                    waiting_[id] = promise;
                }

                std::string plain;

                put_u32(plain, id);
                plain += request;

                std::string sealed = ansekai::link::seal(ansekai::link::Cipher::ChaCha20Poly1305, send_key_, nonce_of(send_counter_++), "", plain);
                std::string frame;

                put_u32(frame, static_cast<uint32_t>(sealed.size()));
                frame += sealed;

                // A frame that went out in part opens for nobody and nothing can follow it
                if (!sockets::write_all(fd_, frame, until))
                {
                    close();
                    return std::unexpected(Missed::Unsent);
                }
            }

            if (future.wait_until(until) != std::future_status::ready)
            {
                std::scoped_lock lock(mutex_);

                waiting_.erase(id);
                return std::unexpected(Missed::Unanswered);
            }

            auto answer = future.get();

            return answer ? std::expected<Answer, Missed>(std::move(*answer)) : std::unexpected(Missed::Unanswered);
        }

        void close()
        {
            std::scoped_lock lock(mutex_);

            fail_locked();
        }

    private:
        // Every call that waits is without its answer, the link is done
        void fail_locked()
        {
            open_ = false;

            if (fd_ >= 0)
            {
                ::shutdown(fd_, SHUT_RDWR);
            }

            for (auto &[id, promise] : waiting_)
            {
                promise->set_value(std::nullopt);
            }

            waiting_.clear();
        }

        void read_answers()
        {
            uint64_t counter = 0;

            for (;;)
            {
                char head[4];

                if (!sockets::read_all(fd_, head, sizeof(head)))
                {
                    break;
                }

                std::size_t position = 0;
                uint32_t size = 0;

                take_u32(std::string_view(head, 4), position, size);

                if (size > kMaxFrame)
                {
                    break;
                }

                std::string sealed(size, '\0');

                if (!sockets::read_all(fd_, sealed.data(), size))
                {
                    break;
                }

                auto plain = ansekai::link::open(ansekai::link::Cipher::ChaCha20Poly1305, receive_key_, nonce_of(counter++), "", sealed);
                uint32_t id = 0;
                std::size_t offset = 0;

                if (!plain || !take_u32(*plain, offset, id))
                {
                    break;
                }

                std::scoped_lock lock(mutex_);
                auto found = waiting_.find(id);

                if (found != waiting_.end())
                {
                    found->second->set_value(decode_answer(std::string_view(*plain).substr(offset)));
                    waiting_.erase(found);
                }
            }

            close();
        }

        std::string member_;
        std::string host_;
        uint16_t port_;
        int fd_ = -1;
        std::string send_key_;
        std::string receive_key_;
        uint64_t send_counter_ = 0;
        uint32_t next_id_ = 1;
        std::atomic<bool> open_ = false; // Read without the lock to pick a link, the reader thread clears it when the link breaks
        std::timed_mutex writing_; // The counter and the bytes that go out, taken before the other one
        std::mutex mutex_;         // Who waits for which answer, nobody holds it while the network is slow
        std::map<uint32_t, std::shared_ptr<std::promise<std::optional<Answer>>>> waiting_;
        std::thread reader_;
    };

    // The links of this server to each member, a member that couldn't be reached rests a while
    struct Links
    {
        std::mutex mutex;
        std::map<std::string, std::shared_ptr<TcpLink>> tcp;
        std::map<std::string, std::shared_ptr<ansekai::network::quic::Client>> quic;
        std::map<std::string, Clock::time_point> resting;
    };

    Links &links()
    {
        static Links value;

        return value;
    }

    std::shared_ptr<TcpLink> tcp_link(const std::string &member, const std::string &host, uint16_t port, Clock::time_point until)
    {
        Links &all = links();
        std::shared_ptr<TcpLink> link;
        std::shared_ptr<TcpLink> before; // Goes once the lock is free, its thread may still be busy

        {
            std::scoped_lock lock(all.mutex);

            if (auto resting = all.resting.find(member); resting != all.resting.end() && resting->second > Clock::now())
            {
                return nullptr;
            }

            if (auto found = all.tcp.find(member); found != all.tcp.end() && found->second->alive())
            {
                return found->second;
            }

            link = std::make_shared<TcpLink>(member, host, port);
            before = std::exchange(all.tcp[member], link);
        }

        before.reset();

        // Two callers may open at once, both links work and the later one stays in the map
        if (!link->open(until))
        {
            std::scoped_lock lock(all.mutex);

            all.resting[member] = Clock::now() + kRestAfterFailure;

            // The link of the other caller may have opened meanwhile, it stays
            if (auto found = all.tcp.find(member); found != all.tcp.end() && found->second == link)
            {
                all.tcp.erase(found);
            }

            return nullptr;
        }

        return link;
    }

    // What a member signs over QUIC: who it is and the secret of the connection
    std::string signed_quic(std::string_view network, std::string_view name, std::string_view secret)
    {
        return "peer-quic\n" + std::string(network) + "\n" + std::string(name) + "\n" + ansekai::auth::sha256_hex(std::string(secret));
    }

    std::string quic_hello(std::string_view secret)
    {
        auto settings = ansekai::site::settings();

        if (settings->member_private.empty() || settings->node_name.empty() || settings->node_name.size() > 255)
        {
            return "";
        }

        return std::string(1, static_cast<char>(settings->node_name.size())) + settings->node_name +
               ansekai::auth::sign(settings->member_private, signed_quic(settings->network_id, settings->node_name, secret));
    }

    std::shared_ptr<ansekai::network::quic::Client> quic_link(const std::string &member, const std::string &host, uint16_t port)
    {
        Links &all = links();
        std::shared_ptr<ansekai::network::quic::Client> before; // Goes once the lock is free, it waits for its thread
        std::scoped_lock lock(all.mutex);

        if (auto resting = all.resting.find(member); resting != all.resting.end() && resting->second > Clock::now())
        {
            return std::shared_ptr<ansekai::network::quic::Client>();
        }

        if (auto found = all.quic.find(member); found != all.quic.end() && found->second->alive())
        {
            return found->second;
        }

        // The certificate is checked like HTTPS checks it, a member over plain HTTP on a machine of a developer has none
        auto client = std::make_shared<ansekai::network::quic::Client>(host, port, ansekai::network::url_of(member).starts_with("https://"), quic_hello);

        before = std::exchange(all.quic[member], client);

        return client;
    }

    // Take the links to a member out of the map, whoever still uses one keeps it until its call is over
    void let_go(const std::string &member, bool rests)
    {
        Links &all = links();
        std::shared_ptr<TcpLink> tcp;
        std::shared_ptr<ansekai::network::quic::Client> quic;

        // A link that ends waits for its thread, the calls to other members don't wait along
        std::scoped_lock lock(all.mutex);

        if (rests)
        {
            all.resting[member] = Clock::now() + kRestAfterFailure;
        }

        if (auto found = all.tcp.find(member); found != all.tcp.end())
        {
            tcp = std::move(found->second);
            all.tcp.erase(found);
        }

        if (auto found = all.quic.find(member); found != all.quic.end())
        {
            quic = std::move(found->second);
            all.quic.erase(found);
        }
    }

    // A connection of another member on the TCP server
    struct Incoming
    {
        Incoming(tsunagi::net::tcp::Stream accepted, std::string address) : stream(std::move(accepted)), ip(std::move(address))
        {
        }

        tsunagi::net::tcp::Stream stream;
        std::string ip;
        std::string member;
        std::string key; // What the member signed its hello with
        std::string pending;
        Clock::time_point opened = Clock::now();
        bool ready = false;
        std::string receive_key;
        std::string send_key;
        uint64_t receive_counter = 0;
        uint64_t send_counter = 0;
    };

    struct TcpServer
    {
        TcpServer(tsunagi::Loop &given_loop, const ansekai::http::Router &given_router) : loop(given_loop), router(given_router)
        {
        }

        tsunagi::Loop &loop;
        const ansekai::http::Router &router;
        ansekai::core::ThreadPool pool{kServerThreads, {.queue = kServerQueue, .lane = kServerQueue / 4, .group = 0, .running = kThreadsOfMember}};
        std::unordered_map<uint64_t, Incoming> connections;
        uint64_t next = 1;
    };

    void send_frame(TcpServer &server, uint64_t id, std::string_view plain)
    {
        auto found = server.connections.find(id);

        if (found == server.connections.end())
        {
            return;
        }

        Incoming &connection = found->second;
        std::string sealed = ansekai::link::seal(ansekai::link::Cipher::ChaCha20Poly1305, connection.send_key, nonce_of(connection.send_counter++), "", plain);
        std::string frame;

        put_u32(frame, static_cast<uint32_t>(sealed.size()));
        frame += sealed;

        // A member that calls and never reads its answers would keep all of them here
        if (connection.stream.pending_bytes() + frame.size() > kMaxUnread)
        {
            server.connections.erase(found);
            return;
        }

        auto buffer = server.loop.allocate(frame.size());

        if (!buffer || !buffer->append(frame))
        {
            server.connections.erase(found);
            return;
        }

        connection.stream.write(std::move(*buffer));
    }

    // The hello of a member: the key of gossip, a recent time and a nonce, then frames that are sealed both ways
    bool take_hello(TcpServer &server, uint64_t id, Incoming &connection)
    {
        auto settings = ansekai::site::settings();
        std::string_view data = connection.pending;

        if (data.size() < kMagic.size() + 1)
        {
            return true;
        }

        bool signs = data.starts_with(kSignedMagic);
        std::size_t name_size = static_cast<uint8_t>(data[kMagic.size()]);
        std::size_t size = kMagic.size() + 1 + name_size + 8 + kNonceSize + (signs ? kExchangeSize + kSignatureSize : kMacSize * 2);

        // The hello of the key of gossip alone is of a member from before member keys, a network that reads only signed formats takes none
        if ((!signs && (!data.starts_with(kMagic) || !ansekai::network::protocol::readable(1))) || settings->gossip_key.empty())
        {
            return false;
        }

        if (data.size() < size)
        {
            return true;
        }

        std::size_t position = kMagic.size() + 1;
        std::string name(data.substr(position, name_size));
        uint32_t high = 0;
        uint32_t low = 0;

        position += name_size;
        take_u32(data, position, high);
        take_u32(data, position, low);

        int64_t time = static_cast<int64_t>((static_cast<uint64_t>(high) << 32) | low);
        std::string client_nonce(data.substr(position, kNonceSize));
        std::string server_nonce = ansekai::auth::random_token(kNonceSize / 2);
        std::string key = known_key(name);
        std::string welcome;
        int64_t now = now_seconds();

        if (time < now - kHandshakeLife || time > now + kHandshakeLife)
        {
            return false;
        }

        // A member with a key signs its hello, the hello of the key of gossip alone would let any member say it is this one
        if (signs)
        {
            std::string client_exchange(data.substr(position + kNonceSize, kExchangeSize));
            auto exchange = ansekai::auth::exchange_keys();
            std::string secret = ansekai::auth::exchange_secret(exchange.private_key, client_exchange);

            if (key.empty() || settings->member_private.empty() || secret.empty() ||
                !ansekai::auth::verify_signature(key, signed_hello(settings->network_id, name, time, client_nonce, client_exchange),
                                                 data.substr(position + kNonceSize + kExchangeSize, kSignatureSize)))
            {
                return false;
            }

            welcome = std::string(kSignedMagic) + server_nonce + exchange.public_key +
                      ansekai::auth::sign(settings->member_private, signed_welcome(settings->network_id, settings->node_name, client_nonce, server_nonce, client_exchange,
                                                                                    exchange.public_key));
            connection.receive_key = direction_key(settings->gossip_key, "peer-request", client_nonce + server_nonce + secret);
            connection.send_key = direction_key(settings->gossip_key, "peer-answer", client_nonce + server_nonce + secret);
        }
        else
        {
            if (!key.empty() || !ansekai::auth::same_text(std::string(data.substr(position + kNonceSize, kMacSize * 2)), hello_mac(settings->gossip_key, name, time, client_nonce)))
            {
                return false;
            }

            welcome = std::string(kMagic) + server_nonce + welcome_mac(settings->gossip_key, client_nonce, server_nonce);
            connection.receive_key = direction_key(settings->gossip_key, "peer-request", client_nonce + server_nonce);
            connection.send_key = direction_key(settings->gossip_key, "peer-answer", client_nonce + server_nonce);
        }

        // One member can't take the descriptors and the memory of the others
        if (std::ranges::count_if(server.connections, [&name](const auto &entry) { return entry.second.ready && entry.second.member == name; }) >= static_cast<std::ptrdiff_t>(kMaxOfMember))
        {
            return false;
        }

        connection.pending.erase(0, size);
        connection.member = name;
        connection.key = key;
        connection.ready = true;

        auto buffer = server.loop.allocate(welcome.size());

        if (!buffer || !buffer->append(welcome))
        {
            return false;
        }

        connection.stream.write(std::move(*buffer));
        (void)id;

        return true;
    }

    bool take_frames(TcpServer &server, uint64_t id, Incoming &connection)
    {
        for (;;)
        {
            std::size_t position = 0;
            uint32_t size = 0;

            if (!take_u32(connection.pending, position, size))
            {
                return true;
            }

            if (size > kMaxFrame)
            {
                return false;
            }

            if (connection.pending.size() - position < size)
            {
                return true;
            }

            auto plain = ansekai::link::open(ansekai::link::Cipher::ChaCha20Poly1305, connection.receive_key, nonce_of(connection.receive_counter++), "",
                                             std::string_view(connection.pending).substr(position, size));

            connection.pending.erase(0, position + size);

            uint32_t call = 0;
            std::size_t offset = 0;

            if (!plain || !take_u32(*plain, offset, call))
            {
                return false;
            }

            // The route may use the database, the answer comes back to the loop
            bool accepted = server.pool.submit(connection.member, [&server, id, call, request = plain->substr(offset), ip = connection.ip]
            {
                if (auto bytes = ansekai::network::peers::answer_request(server.router, request, ip))
                {
                    std::string answer;

                    put_u32(answer, call);
                    answer += *bytes;

                    server.loop.post([&server, id, answer = std::move(answer)] { send_frame(server, id, answer); });
                }
            });

            if (auto bytes = accepted ? std::nullopt : ansekai::network::peers::busy_answer(server.router, std::string_view(*plain).substr(offset), connection.ip))
            {
                std::string answer;

                put_u32(answer, call);
                answer += *bytes;
                send_frame(server, id, answer);

                // A write that found no memory closed the connection, its reference is gone
                if (!server.connections.contains(id))
                {
                    return false;
                }
            }
        }
    }
} // namespace

/**
 * Run a call of a member for the QUIC server
 */
std::optional<std::string> ansekai::network::peers::answer_request(const http::Router &router, std::string_view request, const std::string &peer)
{
    Taken taken;
    http::Response response = take_request(request, peer, taken) ? run_request(router, taken.request) : http::error_response(400, "bad_request");

    if (response.unheard)
    {
        return std::nullopt;
    }

    std::string answer = encode_answer(response);

    // The other side takes no more than this, a bigger frame would end the connection and every call on it. The number of the call and the tag go along
    return answer.size() + 64 <= kMaxFrame ? answer : encode_answer(http::error_response(507, "answer_too_large"));
}

/**
 * Answer a call this server has no thread for
 */
std::optional<std::string> ansekai::network::peers::busy_answer(const http::Router &router, std::string_view request, const std::string &peer)
{
    Taken taken;

    return take_request(request, peer, taken) && router.unheard(taken.request) ? std::nullopt : std::optional(encode_answer(http::busy_response()));
}

/**
 * Take the calls of other members over QUIC
 */
void ansekai::network::peers::serve_quic(const std::string &address, uint16_t port, const std::string &certificate, const std::string &key, const http::Router &router)
{
    auto member = [](std::string_view name, std::string_view signature, std::string_view secret)
    {
        std::string key = known_key(std::string(name));
        bool signs = !key.empty() && ansekai::auth::verify_signature(key, signed_quic(ansekai::site::settings()->network_id, name, secret), signature);

        return signs ? key : std::string();
    };
    auto member_keys = []
    {
        std::map<std::string, std::string> keys;

        for (const auto &[name, health] : ansekai::network::gossip::health())
        {
            keys[name] = health.key;
        }

        return keys;
    };

    ansekai::webtransport::Server server(
        {.address = address, .port = port, .certificate = certificate, .key = key, .rooms = false, .peers = &router, .member = member, .member_keys = member_keys});

    std::cout << "members call on quic " << address << ":" << port << std::endl;
    server.run();
}

/**
 * Names of the transports
 */
std::string_view ansekai::network::peers::name_of(Transport transport)
{
    switch (transport)
    {
        case Transport::Http:
            return "http";
        case Transport::Tcp:
            return "tcp";
        case Transport::Quic:
            return "quic";
    }

    return "http";
}

std::optional<Transport> ansekai::network::peers::transport_from(std::string_view name)
{
    for (Transport transport : {Transport::Http, Transport::Tcp, Transport::Quic})
    {
        if (name == name_of(transport))
        {
            return transport;
        }
    }

    return std::nullopt;
}

Transport ansekai::network::peers::transport()
{
    return static_cast<Transport>(current_transport.load());
}

void ansekai::network::peers::set_transport(Transport transport)
{
    current_transport = static_cast<int>(transport);
}

Counts ansekai::network::peers::counts(Transport transport)
{
    const Counter &counter = counters[static_cast<std::size_t>(transport)];
    int64_t calls = counter.calls;

    return {calls, counter.fell_back, calls > 0 ? counter.micros / calls : 0};
}

/**
 * Let the connections to a member go
 */
void ansekai::network::peers::drop(const std::string &member)
{
    let_go(member, false);
}

/**
 * Send a request to a member over the transport of the network
 */
std::expected<Answer, Missed> ansekai::network::peers::call(const std::string &member, std::string_view method, std::string_view target, const Headers &headers, std::string_view body,
                                                    std::string_view content_type, std::chrono::milliseconds timeout)
{
    Transport using_transport = transport();

    if (using_transport == Transport::Http)
    {
        counters[0].calls++;
        return std::unexpected(Missed::Unsent);
    }

    Counter &counter = counters[static_cast<std::size_t>(using_transport)];
    auto address = peer_address(member, using_transport);
    auto started = Clock::now();
    auto until = started + timeout;

    counter.calls++;

    if (!address)
    {
        counter.fell_back++;
        return std::unexpected(Missed::Unsent);
    }

    std::string request = encode_request(method, target, headers, body, content_type);
    std::expected<Answer, Missed> answer = std::unexpected(Missed::Unsent);
    bool tried = false; // A call while the member rests, or that opened no link, doesn't make the rest longer: a busy member would never come back

    if (using_transport == Transport::Tcp)
    {
        if (auto link = tcp_link(member, address->first, address->second, until))
        {
            tried = true;
            answer = link->call(request, until);
        }
    }
    else if (auto client = quic_link(member, address->first, address->second))
    {
        tried = true;

        auto bytes = client->call(request, std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()));

        if (!bytes)
        {
            answer = std::unexpected(bytes.error());
        }
        else if (auto decoded = decode_answer(*bytes))
        {
            answer = std::move(*decoded);
        }
        else
        {
            answer = std::unexpected(Missed::Unanswered);
        }
    }

    // A streaming route takes HTTP, a member that didn't answer rests a while
    if (!answer || (answer->status == 501 && answer->body.find("peer_unsupported") != std::string::npos))
    {
        if (tried && !answer)
        {
            let_go(member, true);
        }

        counter.fell_back++;
        return std::unexpected(answer ? Missed::Unsent : answer.error());
    }

    counter.micros += std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();

    return answer;
}

/**
 * Take the calls of other members on TCP
 */
void ansekai::network::peers::serve_tcp(const std::string &address, uint16_t port, const http::Router &router)
{
    tsunagi::Loop loop({.entries = 1024, .buffer_count = 1024, .buffer_size = 16384});
    auto listener = tsunagi::net::tcp::Listener::listen(loop, address, port);
    TcpServer server(loop, router);

    listener.on_accept([&server](tsunagi::net::tcp::AcceptResult accepted)
    {
        if (!accepted)
        {
            return;
        }

        // Anyone who reaches the port can connect, only a member gets past the hello, so the rest can't keep the descriptors of the server
        if (static_cast<std::size_t>(std::ranges::count_if(server.connections, [](const auto &entry) { return !entry.second.ready; })) >= kMaxStrangers)
        {
            return;
        }

        uint64_t id = server.next++;
        std::string ip = ansekai::http::peer_address(accepted->fd());

        ansekai::network::sockets::watch(accepted->fd());

        auto &connection = server.connections.try_emplace(id, std::move(*accepted), std::move(ip)).first->second;

        connection.stream.on_recv([&server, id](tsunagi::net::tcp::RecvResult data)
        {
            auto found = server.connections.find(id);

            if (found == server.connections.end())
            {
                return;
            }

            if (!data || data->empty())
            {
                server.connections.erase(found);
                return;
            }

            Incoming &connection = found->second;

            connection.pending += data->data();

            if (connection.pending.size() > kMaxFrame + 8)
            {
                server.connections.erase(found);
                return;
            }

            bool good = connection.ready ? take_frames(server, id, connection) : take_hello(server, id, connection) && (!connection.ready || take_frames(server, id, connection));

            if (!good)
            {
                server.connections.erase(id);
            }
        });
    });

    tsunagi::Timer sweep(loop);

    sweep.every(std::chrono::seconds(1), [&server]
    {
        auto health = ansekai::network::gossip::health();

        // A member that was taken out, or that signs with another key now, has no connection here from before
        std::erase_if(server.connections, [&health, now = Clock::now()](const auto &entry)
        {
            const Incoming &connection = entry.second;

            if (!connection.ready)
            {
                return now - connection.opened > kHelloLife;
            }

            auto known = health.find(connection.member);

            return known == health.end() || known->second.key != connection.key;
        });
    });

    std::cout << "members call on tcp " << address << ":" << port << std::endl;
    loop.run();
}
