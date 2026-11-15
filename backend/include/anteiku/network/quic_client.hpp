#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

// A QUIC connection to a member for its calls, every call on a stream of its own so a slow one holds nothing back
// It runs on a thread of its own and ends when the other side goes quiet, the next call makes a new one
namespace anteiku::network::quic
{
    inline constexpr std::string_view kAlpn = "anteiku-peer";

    class Client
    {
    public:
        // Verify checks the certificate like HTTPS does, a machine of a developer has none to check
        Client(std::string host, uint16_t port, bool verify);

        // Destructor
        ~Client();

        Client(const Client &) = delete;
        Client &operator=(const Client &) = delete;

        bool alive() const;

        // Send the bytes of a request with the end of the stream, the bytes of the answer come back, nothing when they didn't in time
        std::optional<std::string> call(std::string request, std::chrono::milliseconds timeout);

        struct State;

    private:
        std::shared_ptr<State> state_;
    };
} // namespace anteiku::network::quic
