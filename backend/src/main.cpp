#include "ansekai/auth/deploy_keys.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/cache/routes.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/data/routes.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/db/migrations.hpp"
#include "ansekai/games/routes.hpp"
#include "ansekai/link/server.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/players/stopped.hpp"
#include "ansekai/plugins/routes.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/storage/routes.hpp"
#include "ansekai/storage/storage.hpp"
#include "ansekai/http/server.hpp"
#include "ansekai/usage/usage.hpp"
#include "ansekai/webtransport/server.hpp"

#include <curl/curl.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <mutex>
#include <stop_token>
#include <thread>

using ansekai::http::Request;
using ansekai::http::Response;

constexpr std::chrono::seconds kTickPeriod(5);

int main()
{
    try
    {
        ansekai::core::load_env_file(ANSEKAI_SOURCE_DIR "/.env");

        ansekai::core::Config config = ansekai::core::load_config();

        // Must run before any thread touches curl
        curl_global_init(CURL_GLOBAL_DEFAULT);

        ansekai::db::configure(config.database_url);
        ansekai::db::run_migrations(ansekai::db::thread_connection(), ANSEKAI_SOURCE_DIR "/migrations");
        ansekai::site::load(ansekai::db::thread_connection());
        ansekai::network::start(ansekai::db::thread_connection(), config);
        ansekai::network::homes::load(ansekai::db::thread_connection());

        // Usage and logs of the whole network, a server keeps starting while the cluster is away
        ansekai::scylla::start(config, ANSEKAI_SOURCE_DIR "/cql");

        ansekai::storage::open(config.storage_path.empty() ? ANSEKAI_SOURCE_DIR "/storage" : config.storage_path);
        ansekai::cache::open(config.cache_path.empty() ? ANSEKAI_SOURCE_DIR "/cache" : config.cache_path, config.cache_memory);

        ansekai::link::SessionTable sessions;

        ansekai::http::Server server({.address = config.address,
                                      .port = config.port,
                                      .tls_certificate = config.tls_certificate,
                                      .tls_key = config.tls_key,
                                      .tls_address = config.link_address,
                                      .tls_port = config.tls_port});

        server.router().add("GET", "/api/hello", [](const Request &)
        {
            return Response{.body = R"({"message":"Hello from Ansekai"})"};
        });

        // Before setup only this machine is answered, a private site keeps the panel on it too
        server.router().set_gate(ansekai::site::gate);

        ansekai::site::add_routes(server.router(), config);
        ansekai::site::add_user_routes(server.router());
        ansekai::site::add_doc_routes(server.router());
        ansekai::site::add_pre_registration_routes(server.router());
        ansekai::site::add_status_routes(server.router());
        ansekai::site::add_numbers_routes(server.router());
        ansekai::site::add_observe_routes(server.router());
        ansekai::network::add_routes(server.router(), config);
        ansekai::network::homes::add_routes(server.router());

        // The panel of the main reaches games on other servers through their homes
        server.router().set_forward([](const Request &request)
        {
            if (auto held = ansekai::auth::refuse_held(request))
            {
                return held;
            }

            return ansekai::network::homes::forward(request);
        });
        ansekai::auth::add_routes(server.router(), config);
        ansekai::auth::add_deploy_key_routes(server.router());
        ansekai::games::add_routes(server.router());
        ansekai::players::add_routes(server.router(), config, sessions);
        ansekai::data::add_routes(server.router());
        ansekai::realtime::add_routes(server.router());
        ansekai::storage::add_routes(server.router());
        ansekai::cache::add_routes(server.router());

        ansekai::usage::add_routes(server.router());
        ansekai::plugins::add_routes(server.router());
        ansekai::loops::add_routes(server.router());
        ansekai::rooms::add_routes(server.router(), config, sessions);

        // A socket with a ticket belongs to a room, the rest to the modules of a game
        server.set_sockets({[](const ansekai::http::Request &request, std::string &game_id)
                            { return request.query_value("ticket").empty() ? ansekai::players::socket_accept(request, game_id) : ansekai::rooms::socket_accept(request, game_id); },
                            [](const std::string &game_id, std::string_view ip, const std::shared_ptr<ansekai::realtime::Channel> &channel, std::string_view message, bool binary)
                            {
                                return game_id.starts_with(ansekai::rooms::kSocketPrefix) ? ansekai::rooms::socket_message(game_id, channel, message, binary)
                                                                                          : ansekai::players::socket_message(game_id, ip, channel, message);
                            },
                            [](const std::string &game_id)
                            { return game_id.starts_with(ansekai::rooms::kSocketPrefix) ? ansekai::rooms::socket_closed(game_id) : ansekai::players::clients_stopped(game_id); },
                            ansekai::storage::open_tunnel});

        ansekai::link::Server link({.address = config.link_address, .tcp_port = config.tcp_port, .udp_port = config.udp_port},
                                   sessions, [](const std::string &game_id, std::string_view transport, std::string_view ip, const std::shared_ptr<ansekai::realtime::Channel> &channel, std::string_view message)
                                   {
                                       // A session of a room was opened with its ticket, everything else belongs to the modules of a game
                                       return game_id.starts_with(ansekai::rooms::kSocketPrefix) ? ansekai::rooms::link_message(game_id, channel, message)
                                                                                                 : ansekai::players::link_call(game_id, transport, ip, channel, message);
                                   });

        std::jthread link_thread([&link]
        {
            try
            {
                link.run();
            }
            catch (const std::exception &error)
            {
                std::cerr << "link server failed: " << error.what() << std::endl;
            }
        });

        // Rooms in browsers over WebTransport, on UDP with the certificate of TLS
        // It listens where the other ports of game clients do, the address of the server itself can stay on this machine behind a proxy
        std::unique_ptr<ansekai::webtransport::Server> webtransport;

        if (!config.tls_certificate.empty() && config.webtransport_port != 0)
        {
            try
            {
                webtransport = std::make_unique<ansekai::webtransport::Server>(
                    ansekai::webtransport::Options{.address = config.link_address, .port = config.webtransport_port, .certificate = config.tls_certificate, .key = config.tls_key,
                                                   .files = ansekai::storage::open_tunnel});
                std::cout << "webtransport on udp " << config.link_address << ":" << config.webtransport_port << std::endl;
            }
            catch (const std::exception &error)
            {
                std::cerr << "webtransport failed: " << error.what() << std::endl;
            }
        }

        // Other members call this server over TCP and QUIC on the peer port, HTTP stays open for them too
        std::jthread peers_tcp([&config, &server]
        {
            try
            {
                if (config.peer_port != 0)
                {
                    ansekai::network::peers::serve_tcp(config.gossip_address, config.peer_port, server.router());
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "calls of members over tcp failed: " << error.what() << std::endl;
            }
        });

        std::jthread peers_quic([&config, &server]
        {
            try
            {
                if (config.peer_port != 0)
                {
                    ansekai::network::peers::serve_quic(config.gossip_address, config.peer_port, config.tls_certificate, config.tls_key, server.router());
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "calls of members over quic failed: " << error.what() << std::endl;
            }
        });

        std::jthread webtransport_thread([&webtransport]
        {
            if (!webtransport)
            {
                return;
            }

            try
            {
                webtransport->run();
            }
            catch (const std::exception &error)
            {
                std::cerr << "webtransport failed: " << error.what() << std::endl;
            }
        });

        // Every server tells what the accounts keep on it and learns what they keep elsewhere
        std::jthread usage_sharing([](std::stop_token stop) { ansekai::usage::share(stop); });

        // The main finishes games whose home didn't answer at once
        std::jthread network_jobs([](std::stop_token stop) { ansekai::network::homes::run(stop); });

        // Members of the network watch each other, a server that isn't in one yet waits inside
        std::jthread gossip_thread([&config]
        {
            try
            {
                ansekai::network::gossip::run(config);
            }
            catch (const std::exception &error)
            {
                std::cerr << "gossip failed: " << error.what() << std::endl;
            }
        });

        ansekai::loops::resume(ansekai::db::thread_connection());
        ansekai::rooms::forget_lost(ansekai::db::thread_connection());

        // Mails to accounts go out in the background, none while the mail server isn't set
        ansekai::mail::configure(config);
        std::jthread mail_thread([](std::stop_token stop) { ansekai::mail::run(stop); });

        // The main counts the minutes of every region for the status of the landing
        std::jthread status_thread([&config](std::stop_token stop) { ansekai::site::run_status(stop, std::chrono::seconds(config.status_minute_seconds)); });

        // Matching, and rooms that run on other servers than their games
        std::jthread rooms_thread([](std::stop_token stop) { ansekai::rooms::network::run(stop); });

        // Numbers of the last seconds are lost in a crash, the database doesn't pay for every message
        std::jthread ticker_thread([](std::stop_token stop)
        {
            std::mutex mutex;
            std::condition_variable_any wake;
            std::unique_lock lock(mutex);

            while (!wake.wait_for(lock, stop, kTickPeriod, [] { return false; }))
            {
                try
                {
                    ansekai::plugins::run_due_jobs();
                    ansekai::loops::flush_logs(ansekai::db::thread_connection());
                    ansekai::loops::meter_memory();
                    ansekai::rooms::flush_logs(ansekai::db::thread_connection());
                    ansekai::rooms::meter_memory();
                    ansekai::usage::meter().flush(ansekai::db::thread_connection());
                    ansekai::storage::sweep(ansekai::db::thread_connection());
                    ansekai::cache::sweep();
                }
                catch (const std::exception &error)
                {
                    std::cerr << "tick failed: " << error.what() << std::endl;
                }

                if (stop.stop_requested())
                {
                    break;
                }
            }
        });

        std::cout << "listening on http://" << config.address << ":" << config.port << std::endl;

        server.run();
    }
    catch (const std::exception &error)
    {
        std::cerr << "startup failed: " << error.what() << std::endl;
        return EXIT_FAILURE;
    }
}
