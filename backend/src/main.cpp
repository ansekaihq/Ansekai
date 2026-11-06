#include "anteiku/http/server.hpp"

#include <iostream>

using anteiku::http::Request;
using anteiku::http::Response;

int main()
{
    anteiku::http::ServerOptions options;
    anteiku::http::Server server(options);

    server.router().add("GET", "/api/hello", [](const Request &)
    {
        return Response{.body = R"({"message":"Hello from Anteiku"})"};
    });

    std::cout << "listening on http://" << options.address << ":" << options.port << std::endl;

    server.run();
}
