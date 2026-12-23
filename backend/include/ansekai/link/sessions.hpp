#pragma once

#include "ansekai/link/cipher.hpp"
#include "ansekai/realtime/hub.hpp"

#include "tsunagi/net/address.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
        std::string counts_for; // The game whose share of the table and the threads it takes, a session of a room has the room as its game
        std::string address; // Whose place in the table it has
        bool ordered = true; // Messages run in the order of their ids

        uint64_t send_counter = 0;
        uint64_t highest = 0; // Biggest counter that came from the client
        uint64_t seen = 0;    // Which of the counters below it came, one bit each

        uint32_t next_id = 1; // Next message of an ordered session
        std::map<uint32_t, std::string> waiting;   // Messages that came before their turn
        std::map<uint32_t, std::string> responses; // Answers that a lost packet may ask for again
        std::size_t waiting_bytes = 0;
        std::size_t response_bytes = 0;
        std::chrono::steady_clock::time_point waiting_since = {}; // The message whose turn it is didn't come since then
        std::shared_ptr<std::atomic<std::size_t>> held;           // Both, for all sessions together
        bool heard = false;                                       // A packet came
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

        // Destructor, what it kept is given back to the memory all sessions share
        ~Session();

        // Remember a counter, false means that it was used before or that it is too old
        bool accept_counter(uint64_t counter);

        // Keep a message until its turn, false when it has to come again: it is too far ahead, or there is no room for it
        bool wait(uint32_t id, std::string text);

        // Take the message whose turn it is, nothing when it didn't come yet
        std::optional<std::string> take_next();

        // Keep an answer for a client that asks for it again, the oldest ones go
        void keep_answer(uint32_t id, std::string answer);

        // The message whose turn it is doesn't come any more, those behind it go
        void give_up_waiting(std::chrono::steady_clock::time_point now);
    };

    // Sessions of all clients
    class SessionTable
    {
    public:
        // Create a session for a client at an address, it gives nothing if the table, the share of the game or the one of the address is full
        // A session of a room has the room and its player as its game, it counts for the game of the room
        std::shared_ptr<Session> create(std::string game_id, Cipher cipher, bool ordered, std::string_view ip, std::string_view counts_for = {});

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
        std::unordered_map<std::string, std::size_t> of_game_;    // Sessions of each game, one game takes a part of the table
        std::unordered_map<std::string, std::size_t> of_address_; // And of each address that asked for them
        std::shared_ptr<std::atomic<std::size_t>> held_ = std::make_shared<std::atomic<std::size_t>>(0);
    };
} // namespace ansekai::link
