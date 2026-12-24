#pragma once

#include "ansekai/network/peers.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>

// A QUIC connection to a member for its calls, every call on a stream of its own so a slow one holds nothing back
// It runs on a thread of its own and ends when the other side goes quiet, the next call makes a new one
namespace ansekai::network::quic
{
    inline constexpr std::string_view kAlpn = "ansekai-peer/2";

    // A call starts with who sends it: the size of the name, the name and a signature of the secret the two ends of the connection share, so nothing
    // of it works on another connection. Servers before this had no such start and named their protocol without a number, they get HTTP
    inline constexpr std::string_view kSecretLabel = "EXPORTER-ansekai-peer";
    inline constexpr std::size_t kSecretSize = 32;
    inline constexpr std::size_t kSignatureSize = 128; // Ed25519 as hex
    inline constexpr std::size_t kMaxWaiting = 64 * 1024 * 1024; // Bytes of calls that wait for the connection, the next ones go over HTTP

    class Client
    {
    public:
        // Makes the start of every call from the shared secret of the connection, empty when this server can't sign
        using Hello = std::function<std::string(std::string_view secret)>;

        // Verify checks the certificate like HTTPS does, a machine of a developer has none to check
        Client(std::string host, uint16_t port, bool verify, Hello hello);

        // Destructor
        ~Client();

        Client(const Client &) = delete;
        Client &operator=(const Client &) = delete;

        // Does it take another call, false once it ended or the other side allows no more streams: the calls on it go on, the next one makes a new connection
        bool alive() const;

        // Send the bytes of a request with the end of the stream, the bytes of the answer come back, or why they didn't in time
        std::expected<std::string, peers::Missed> call(std::string request, std::chrono::milliseconds timeout);

        struct State;

    private:
        std::shared_ptr<State> state_;
    };
} // namespace ansekai::network::quic
