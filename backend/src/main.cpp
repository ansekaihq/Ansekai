#include "anteiku/auth/routes.hpp"
#include "anteiku/core/config.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/db/migrations.hpp"
#include "anteiku/games/routes.hpp"
#include "anteiku/players/routes.hpp"
#include "anteiku/http/server.hpp"

#include <curl/curl.h>

#include <cstdlib>
#include <exception>
#include <iostream>

using anteiku::http::Request;
using anteiku::http::Response;

int main()
{
    try
    {
        anteiku::core::load_env_file(ANTEIKU_SOURCE_DIR "/.env");

        anteiku::core::Config config = anteiku::core::load_config();

        // Must run before any thread touches curl
        curl_global_init(CURL_GLOBAL_DEFAULT);

        anteiku::db::configure(config.database_url);
        anteiku::db::run_migrations(anteiku::db::thread_connection(), ANTEIKU_SOURCE_DIR "/migrations");

        anteiku::http::Server server({.address = config.address, .port = config.port});

        server.router().add("GET", "/api/hello", [](const Request &)
        {
            return Response{.body = R"({"message":"Hello from Anteiku"})"};
        });

        anteiku::auth::add_routes(server.router(), config);
        anteiku::games::add_routes(server.router());
        anteiku::players::add_routes(server.router());

        std::cout << "listening on http://" << config.address << ":" << config.port << std::endl;

        server.run();
    }
    catch (const std::exception &error)
    {
        std::cerr << "startup failed: " << error.what() << std::endl;
        return EXIT_FAILURE;
    }
}
