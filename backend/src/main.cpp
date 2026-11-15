#include "anteiku/auth/routes.hpp"
#include "anteiku/cache/cache.hpp"
#include "anteiku/cache/routes.hpp"
#include "anteiku/core/config.hpp"
#include "anteiku/data/routes.hpp"
#include "anteiku/db/database.hpp"
#include "anteiku/db/migrations.hpp"
#include "anteiku/games/routes.hpp"
#include "anteiku/link/server.hpp"
#include "anteiku/loops/loops.hpp"
#include "anteiku/network/gossip.hpp"
#include "anteiku/network/homes.hpp"
#include "anteiku/network/network.hpp"
#include "anteiku/network/peers.hpp"
#include "anteiku/players/routes.hpp"
#include "anteiku/players/stopped.hpp"
#include "anteiku/plugins/routes.hpp"
#include "anteiku/realtime/routes.hpp"
#include "anteiku/mail/mail.hpp"
#include "anteiku/rooms/network.hpp"
#include "anteiku/rooms/rooms.hpp"
#include "anteiku/scylla/scylla.hpp"
#include "anteiku/site/site.hpp"
#include "anteiku/storage/routes.hpp"
#include "anteiku/storage/storage.hpp"
#include "anteiku/http/server.hpp"
#include "anteiku/usage/usage.hpp"
#include "anteiku/webtransport/server.hpp"

#include <curl/curl.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <mutex>
#include <stop_token>
#include <thread>

using anteiku::http::Request;
using anteiku::http::Response;

constexpr std::chrono::seconds kTickPeriod(5);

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
        anteiku::site::load(anteiku::db::thread_connection());
        anteiku::network::start(anteiku::db::thread_connection(), config);
        anteiku::network::homes::load(anteiku::db::thread_connection());

        // Usage and logs of the whole network, a server keeps starting while the cluster is away
        anteiku::scylla::start(config, ANTEIKU_SOURCE_DIR "/cql");

        anteiku::storage::open(config.storage_path.empty() ? ANTEIKU_SOURCE_DIR "/storage" : config.storage_path);
        anteiku::cache::open(config.cache_path.empty() ? ANTEIKU_SOURCE_DIR "/cache" : config.cache_path, config.cache_memory);

        anteiku::link::SessionTable sessions;

        anteiku::http::Server server({.address = config.address,
                                      .port = config.port,
                                      .tls_certificate = config.tls_certificate,
                                      .tls_key = config.tls_key,
                                      .tls_address = config.link_address,
                                      .tls_port = config.tls_port});

        server.router().add("GET", "/api/hello", [](const Request &)
        {
            return Response{.body = R"({"message":"Hello from Anteiku"})"};
        });

        // Before setup only this machine is answered, a private site keeps the panel on it too
        server.router().set_gate(anteiku::site::gate);

        anteiku::site::add_routes(server.router(), config);
        anteiku::site::add_user_routes(server.router());
        anteiku::site::add_doc_routes(server.router());
        anteiku::site::add_pre_registration_routes(server.router());
        anteiku::site::add_status_routes(server.router());
        anteiku::site::add_numbers_routes(server.router());
        anteiku::site::add_observe_routes(server.router());
        anteiku::network::add_routes(server.router(), config);
        anteiku::network::homes::add_routes(server.router());

        // The panel of the main reaches games on other servers through their homes
        server.router().set_forward([](const Request &request)
        {
            if (auto held = anteiku::auth::refuse_held(request))
            {
                return held;
            }

            return anteiku::network::homes::forward(request);
        });
        anteiku::auth::add_routes(server.router(), config);
        anteiku::games::add_routes(server.router());
        anteiku::players::add_routes(server.router(), config, sessions);
        anteiku::data::add_routes(server.router());
        anteiku::realtime::add_routes(server.router());
        anteiku::storage::add_routes(server.router());
        anteiku::cache::add_routes(server.router());

        anteiku::usage::add_routes(server.router());
        anteiku::plugins::add_routes(server.router());
        anteiku::loops::add_routes(server.router());
        anteiku::rooms::add_routes(server.router(), config, sessions);

        // A socket with a ticket belongs to a room, the rest to the modules of a game
        server.set_sockets({[](const anteiku::http::Request &request, std::string &game_id)
                            { return request.query_value("ticket").empty() ? anteiku::players::socket_accept(request, game_id) : anteiku::rooms::socket_accept(request, game_id); },
                            [](const std::string &game_id, std::string_view ip, const std::shared_ptr<anteiku::realtime::Channel> &channel, std::string_view message, bool binary)
                            {
                                return game_id.starts_with(anteiku::rooms::kSocketPrefix) ? anteiku::rooms::socket_message(game_id, channel, message, binary)
                                                                                          : anteiku::players::socket_message(game_id, ip, channel, message);
                            },
                            [](const std::string &game_id)
                            { return game_id.starts_with(anteiku::rooms::kSocketPrefix) ? anteiku::rooms::socket_closed(game_id) : anteiku::players::clients_stopped(game_id); }});

        anteiku::link::Server link({.address = config.link_address, .tcp_port = config.tcp_port, .udp_port = config.udp_port},
                                   sessions, [](const std::string &game_id, std::string_view transport, std::string_view ip, const std::shared_ptr<anteiku::realtime::Channel> &channel, std::string_view message)
                                   {
                                       // A session of a room was opened with its ticket, everything else belongs to the modules of a game
                                       return game_id.starts_with(anteiku::rooms::kSocketPrefix) ? anteiku::rooms::link_message(game_id, channel, message)
                                                                                                 : anteiku::players::link_call(game_id, transport, ip, channel, message);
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
        std::unique_ptr<anteiku::webtransport::Server> webtransport;

        if (!config.tls_certificate.empty() && config.webtransport_port != 0)
        {
            try
            {
                webtransport = std::make_unique<anteiku::webtransport::Server>(
                    anteiku::webtransport::Options{.address = config.address, .port = config.webtransport_port, .certificate = config.tls_certificate, .key = config.tls_key});
                std::cout << "webtransport on udp " << config.address << ":" << config.webtransport_port << std::endl;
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
                    anteiku::network::peers::serve_tcp(config.gossip_address, config.peer_port, server.router());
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
                    anteiku::network::peers::serve_quic(config.gossip_address, config.peer_port, config.tls_certificate, config.tls_key, server.router());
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
        std::jthread usage_sharing([](std::stop_token stop) { anteiku::usage::share(stop); });

        // The main finishes games whose home didn't answer at once
        std::jthread network_jobs([](std::stop_token stop) { anteiku::network::homes::run(stop); });

        // Members of the network watch each other, a server that isn't in one yet waits inside
        std::jthread gossip_thread([&config]
        {
            try
            {
                anteiku::network::gossip::run(config);
            }
            catch (const std::exception &error)
            {
                std::cerr << "gossip failed: " << error.what() << std::endl;
            }
        });

        anteiku::loops::resume(anteiku::db::thread_connection());
        anteiku::rooms::forget_lost(anteiku::db::thread_connection());

        // Mails to accounts go out in the background, none while the mail server isn't set
        anteiku::mail::configure(config);
        std::jthread mail_thread([](std::stop_token stop) { anteiku::mail::run(stop); });

        // The main counts the minutes of every region for the status of the landing
        std::jthread status_thread([&config](std::stop_token stop) { anteiku::site::run_status(stop, std::chrono::seconds(config.status_minute_seconds)); });

        // Matching, and rooms that run on other servers than their games
        std::jthread rooms_thread([](std::stop_token stop) { anteiku::rooms::network::run(stop); });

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
                    anteiku::plugins::run_due_jobs();
                    anteiku::loops::flush_logs(anteiku::db::thread_connection());
                    anteiku::loops::meter_memory();
                    anteiku::rooms::flush_logs(anteiku::db::thread_connection());
                    anteiku::rooms::meter_memory();
                    anteiku::usage::meter().flush(anteiku::db::thread_connection());
                    anteiku::storage::sweep(anteiku::db::thread_connection());
                    anteiku::cache::sweep();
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
