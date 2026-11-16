#pragma once

#include "ansekai/http/request.hpp"
#include "ansekai/http/response.hpp"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace tsunagi
{
    class Loop;
} // namespace tsunagi

namespace ansekai::core
{
    class ThreadPool;
} // namespace ansekai::core

namespace ansekai::http
{
    // A request whose body or answer doesn't fit in memory, the server calls it on the thread of the loop, one call at a time
    class Exchange
    {
    public:
        virtual ~Exchange() = default;

        // Take a piece of the body, done(false) stops reading and finish() gives the answer
        virtual void write(std::string bytes, std::function<void(bool)> done);

        // The body is over, give the answer, a length in it means that read() gives its body
        virtual void finish(std::function<void(Response)> answer) = 0;

        // Give the next piece of the answer, an empty piece means that it failed and the connection closes
        virtual void read(std::function<void(std::string_view)> piece);
    };

    // Where an exchange runs, it can send work to the thread pool and come back with a post to the loop
    struct StreamContext
    {
        tsunagi::Loop &loop;
        core::ThreadPool &blocking;
    };

    // Runs on the thread pool with the head of the request, a response means no and nothing of the body is read
    using StreamOpen = std::function<std::expected<std::shared_ptr<Exchange>, Response>(const Request &request, uint64_t body_size, StreamContext context)>;
} // namespace ansekai::http
