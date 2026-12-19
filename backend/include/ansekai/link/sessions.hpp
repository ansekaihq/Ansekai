#pragma once

#include "ansekai/link/cipher.hpp"
#include "ansekai/realtime/hub.hpp"

#include "tsunagi/net/address.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ansekai::link
{
    enum class Transport
    {
        Tcp,
        Udp
    };

    // A client that got a key over TLS, everything but the table lookup happens on the thread of the link server
    struct Session
    {
        std::string id;  // Raw bytes
        std::string key; // Raw bytes
        Cipher cipher;
        std::string game_id;
        bool ordered = true; // Messages run in the order of their ids

        uint64_t send_counter = 0;
        uint64_t highest = 0; // Biggest counter that came from the client
        uint64_t seen = 0;    // Which of the counters below it came, one bit each

        uint32_t next_id = 1; // Next message of an ordered session
        std::map<uint32_t, std::string> waiting;   // Messages that came before their turn
        std::map<uint32_t, std::string> responses; // Answers that a lost packet may ask for again
        std::set<uint32_t> running;

        // Where the last packet came from, a client can change its network without a new session
        Transport via = Transport::Udp;
        uint64_t connection = 0;
        tsunagi::net::Address peer;
        std::string ip;

        // Addresses that proved to be the client's: the one that asked for the session over TLS, a TCP connection, or one that sent a probe back.
        // Over UDP anyone can write any address in a packet: one that didn't prove itself gets three times what it sent, so a player can't make
        // the server flood an address of someone else. A few are kept, a phone goes between its Wi-Fi and its mobile network
        std::vector<std::string> proven_ips;
        std::string probe; // What the new address has to send back
        std::chrono::steady_clock::time_point probed = {};
        uint64_t unproven_in = 0;
        uint64_t unproven_out = 0;

        std::shared_ptr<realtime::Channel> channel; // Changes reach the client through this

        std::chrono::steady_clock::time_point last_seen = std::chrono::steady_clock::now();

        // Remember a counter, false means that it was used before or that it is too old
        bool accept_counter(uint64_t counter);
    };

    // Sessions of all clients
    class SessionTable
    {
    public:
        // Create a session, it gives nothing if the table is full
        std::shared_ptr<Session> create(std::string game_id, Cipher cipher, bool ordered);

        // Get a session
        std::shared_ptr<Session> find(std::string_view id);

        // Remove every session of a game, its clients have to open a new one and are refused there
        void remove_game(const std::string &game_id);

        // Remove the sessions that stayed quiet too long
        void expire();

    private:
        // Forget a session in the count of its game, the lock is held
        void forget(const Session &session);

        std::mutex mutex_;
        std::unordered_map<std::string, std::shared_ptr<Session>> sessions_;
        std::unordered_map<std::string, std::size_t> of_game_; // Sessions of each game, one game takes a quarter of the table
    };
} // namespace ansekai::link
