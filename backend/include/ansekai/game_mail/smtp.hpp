#pragma once

#include "ansekai/game_mail/guard.hpp"

#include <curl/curl.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

// Talks to the mail server of a customer. Whoever runs that server may be an attacker: it may answer nothing, answer without an end, one letter a minute, or
// anything else. All that one of them can take is the thread of its own mail, for the time below
namespace ansekai::game_mail
{
    // The sockets of all mails that go out now. curl has places where it waits without looking at its own clock, so somebody else looks at it
    class Watch
    {
    public:
        // More than there are threads that send
        static constexpr std::size_t kPlaces = 256;

        // Keep a socket with the time it has. False when there is no place, then it must not open
        bool add(int socket, std::chrono::steady_clock::time_point until) noexcept;

        // Give a socket another time
        void until(int socket, std::chrono::steady_clock::time_point until) noexcept;

        // Close a socket, its number may belong to another one right after that
        void close(int socket) noexcept;

        // End the sockets whose time is over: every read and write on them fails from now on. Call it once a second
        void look(std::chrono::steady_clock::time_point now) noexcept;

        // End all of them and every one that comes after, the server stops
        void end() noexcept;

        bool ended() noexcept;

    private:
        struct Place
        {
            int socket = -1;
            std::chrono::steady_clock::time_point until;
        };

        std::mutex mutex_;
        std::array<Place, kPlaces> places_;
        bool ended_ = false;
    };

    struct MailServer
    {
        std::string host;
        uint16_t port = 465;
        std::string username;
        std::string password;
        std::string hello; // The name of this machine, the server hears it first
    };

    // How far a mail came
    enum class Stage
    {
        Connect,   // No connection, or the server said something else than hello
        Secure,    // No TLS, or a certificate that isn't of this server
        Login,
        Sender,    // The server doesn't take the address the mail comes from
        Recipient, // It doesn't take the one it goes to
        Data,      // It doesn't want a text now
        Text,      // It has the text and refused it
        Sent
    };

    struct Outcome
    {
        Stage stage = Stage::Connect;
        int code = 0;            // Three digits of the server, 0 when it said nothing
        bool unsure = false;     // It has the whole text and never answered, the mail may have arrived
        bool no_login = false;   // It asks for no login, or for none that this server speaks
        bool wrong_name = false; // Its certificate is of another server or of nobody
        bool blocked = false;    // The name leads to an address that no mail goes to
        bool day_is_full = false; // It says that this account sent enough for today
        bool stopped = false;     // This server ended the talk because it stops, the other side did nothing wrong
        std::chrono::milliseconds took{};
    };

    // One connection to one mail server for a few mails, one after the other. It belongs to one thread
    class Connection
    {
    public:
        Connection(MailServer server, Watch &watch, std::optional<TestServer> test);

        // Destructor, says goodbye to the server
        ~Connection();

        Connection(const Connection &) = delete;
        Connection &operator=(const Connection &) = delete;

        // Hand one mail over, the addresses are strict ones
        Outcome send(const std::string &from, const std::string &to, const std::string &message);

    private:
        Outcome send_once(const std::string &from, const std::string &to, const std::string &message);

        // What the functions below know, plain numbers only: nothing in them may throw through curl
        struct Talk
        {
            Connection *connection = nullptr;
            int socket = -1;
            int opened = 0;             // Sockets of this mail
            bool blocked = false;
            bool secure = false;        // TLS began on this connection, what was said before it counts for nothing
            bool asked = false;         // The server asked for the login
            bool logged_in = false;
            Stage stage = Stage::Connect;
            int last = 0;               // The last number the server said
            int refused = 0;            // The first refusal
            bool day_is_full = false;
            std::size_t heard = 0;      // Bytes of this mail
            const char *text = nullptr;
            std::size_t size = 0;
            std::size_t given = 0;
            bool whole = false;         // curl has the last byte
            bool without_login = false; // The server wanted the text before a login
            std::chrono::steady_clock::time_point until;
        };

        static curl_socket_t open_socket(void *talk, curlsocktype purpose, curl_sockaddr *address) noexcept;
        static int close_socket(void *talk, curl_socket_t socket) noexcept;
        static CURLcode start_tls(CURL *curl, void *context, void *talk) noexcept;
        static std::size_t hear(char *line, std::size_t size, std::size_t count, void *talk) noexcept;
        static std::size_t give(char *buffer, std::size_t size, std::size_t count, void *talk) noexcept;

        MailServer server_;
        Watch &watch_;
        std::optional<TestServer> test_;
        Talk talk_;
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> to_test_{nullptr, curl_slist_free_all};
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl_{nullptr, curl_easy_cleanup};
    };
} // namespace ansekai::game_mail
