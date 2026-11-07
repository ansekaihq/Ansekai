#pragma once

#include "anteiku/core/thread_pool.hpp"
#include "anteiku/http/router.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace anteiku::http
{
    struct ServerOptions
    {
        std::string address = "127.0.0.1"; // The panel stays behind the frontend, it doesn't face the internet
        uint16_t port = 4000;
        unsigned workers = 0; // Zero means one for every physical core
        unsigned blocking_threads = 8; // Database connections and password hashes at the same time
        std::size_t blocking_queue = 256; // Blocking requests that can wait, the next ones get a 503
    };

    // HTTP server on Kagune, every worker has its own loop
    class Server
    {
    public:
        explicit Server(ServerOptions options);

        // Get the routes, they must be ready before run()
        Router &router();

        // Serve until the process ends
        void run();

    private:
        // Serve on the current thread
        void work();

        ServerOptions options_;
        Router router_;
        core::ThreadPool blocking_;
    };
} // namespace anteiku::http
