#pragma once

#include <string>
#include <string_view>

struct ssl_ctx_st;
struct ssl_st;
struct bio_st;

namespace anteiku::tls
{
    // Certificate and settings that all connections share
    class Context
    {
    public:
        // Load PEM files, throws std::runtime_error on failure
        Context(const std::string &certificate, const std::string &private_key);

        // Destructor
        ~Context();

        Context(const Context &) = delete;
        Context &operator=(const Context &) = delete;

        ssl_ctx_st *native() const;

    private:
        ssl_ctx_st *context_;
    };

    // TLS of one connection, it only turns bytes into bytes, the network belongs to the caller
    class Session
    {
    public:
        explicit Session(const Context &context);

        // Destructor
        ~Session();

        Session(const Session &) = delete;
        Session &operator=(const Session &) = delete;

        // Take bytes from the network and add the plain text to plain, false means that the peer broke the rules
        bool feed(std::string_view cipher, std::string &plain);

        // Take plain text to send, the result waits in output()
        bool write(std::string_view plain);

        // Tell the peer that this side is done, the result waits in output()
        void close();

        // Get the bytes that must go to the network
        std::string output();

    private:
        ssl_st *ssl_;
        bio_st *in_;  // The SSL object owns both
        bio_st *out_;
    };
} // namespace anteiku::tls
