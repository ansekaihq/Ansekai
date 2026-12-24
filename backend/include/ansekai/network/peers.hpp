#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ansekai::http
{
    class Router;
} // namespace ansekai::http

// Calls between members without HTTP: one connection that stays open to each member, the calls go on it side by side
// A call is the same request it would be over HTTP, with its signature and its ticket, so the routes don't know the difference
// When a member can't be reached this way the caller takes HTTP for that call
namespace ansekai::network::peers
{
    enum class Transport
    {
        Http, // HTTP with connections that stay open
        Tcp,  // One TCP connection, sealed with a key from the key of gossip
        Quic, // One QUIC connection, every call on its own stream so a slow one holds nothing back
    };

    std::string_view name_of(Transport transport);
    std::optional<Transport> transport_from(std::string_view name);

    // The transport of the network, the main picks it on the network page and every member learns it with the key of gossip
    Transport transport();
    void set_transport(Transport transport);

    struct Answer
    {
        long status = 0;
        std::string content_type;
        std::string body;
    };

    using Headers = std::vector<std::pair<std::string, std::string>>;

    // Why a call has no answer
    enum class Missed
    {
        Unsent,     // The member never had all of it, HTTP has to take it
        Unanswered, // The member may have run it: only a call that may run twice goes over HTTP too
    };

    // Send a request to a member over the transport of the network
    // The target is the path with its query, like /api/network/rooms/join
    // A call that can't wait long gives its time: finding the member, connecting and writing are part of it, past it the answer counts as missing
    std::expected<Answer, Missed> call(const std::string &member, std::string_view method, std::string_view target, const Headers &headers, std::string_view body,
                               std::string_view content_type, std::chrono::milliseconds timeout = std::chrono::seconds(15));

    // What the calls of this server did on each transport since it started, for the network page
    struct Counts
    {
        int64_t calls = 0;
        int64_t fell_back = 0; // Went over HTTP because the transport didn't work
        int64_t average_us = 0;
    };

    Counts counts(Transport transport);

    // Let the connections to a member go, the main took it out of the network
    void drop(const std::string &member);

    // Run the bytes of a call of a member and give the bytes of its answer, the QUIC server uses this for each stream
    // Empty when none goes out, the member waits until the time of its call is over (http::Router::unheard)
    std::optional<std::string> answer_request(const http::Router &router, std::string_view request, const std::string &peer);

    // The same for a call this server has no thread for
    std::optional<std::string> busy_answer(const http::Router &router, std::string_view request, const std::string &peer);

    // Take the calls of other members on TCP on the current thread, the requests go to the router like ones over HTTP
    // The router must live as long as the server
    void serve_tcp(const std::string &address, uint16_t port, const http::Router &router);

    // The same over QUIC, it needs a certificate but members check each other with the key of gossip, not with it
    void serve_quic(const std::string &address, uint16_t port, const std::string &certificate, const std::string &key, const http::Router &router);
} // namespace ansekai::network::peers
