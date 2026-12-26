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

    // How a message of an ordered session stands in line
    enum class Turn
    {
        Passes,  // Waits for nothing: a move, an ack or a pong of a room
        Follows, // After the ones before it that are here: an input of a room
        Ordered  // After every one that was sent before it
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
        bool once = false;   // A session of a room: its moves, inputs and pongs are sent once, one that gets lost never comes

        uint64_t send_counter = 0;
        uint64_t highest = 0; // Biggest counter that came from the client
        uint64_t seen = 0;    // Which of the counters below it came, one bit each

        // A message whose turn didn't come yet
        struct Waiting
        {
            std::string text;
            Turn turn;
        };

        struct Answer
        {
            std::string text;
            std::chrono::steady_clock::time_point since;
        };

        // Messages that came after one that is missing, by the first of each row of them
        struct Row
        {
            uint32_t last;
            std::chrono::steady_clock::time_point since; // The one before them is missing since then
        };

        uint32_t next_id = 1; // The first message of an ordered session that didn't come
        std::map<uint32_t, Row> ahead;
        std::map<uint32_t, uint32_t> missed; // From one to another, nobody waits for these any more; one that comes after all still runs
        std::map<uint32_t, Waiting> waiting;
        uint32_t newest_input = 0; // The last input that ran, an older one says what was
        bool looked_after = false; // The server looks at what waits by itself when a gap had its time
        std::map<uint32_t, Answer> responses; // Answers that a lost packet may ask for again
        std::size_t waiting_bytes = 0;
        std::size_t response_bytes = 0;
        std::shared_ptr<std::atomic<std::size_t>> held; // Both, for all sessions together
        bool heard = false;                             // A packet came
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

        // Is this a message that didn't come before
        bool is_new(uint32_t id) const;

        // A message came, the same one again is no new one
        void came(uint32_t id, std::chrono::steady_clock::time_point now);

        // Keep a message until its turn, false when there is no room for it
        bool wait(uint32_t id, std::string text, Turn turn);

        // The message whose turn it is, nothing when none came or it waits for one that may still come. It stays until it is done with
        // Over TCP nothing comes out of order, so one that is missing there never comes
        std::optional<uint32_t> turn(std::chrono::steady_clock::time_point now);

        // When a message of a room that waits for a missing one goes on without it, nothing when none does
        std::optional<std::chrono::steady_clock::time_point> goes_on() const;

        // Let go of a message that waited
        std::string take(uint32_t id);

        // Let go of all that wait. A module gets them again in their order, what a room gets after that comes late
        void drop_waiting();

        // Keep an answer for a client that asks for it again, the oldest ones go
        void keep_answer(uint32_t id, std::string answer, std::chrono::steady_clock::time_point now);

        // The client doesn't say anything any more, what waits goes
        void give_up_waiting(std::chrono::steady_clock::time_point now);

    private:
        // Nobody waits any more for the messages before the first row
        void skip();

        // Keep only the newest ranges of what was skipped
        void forget_missed();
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
