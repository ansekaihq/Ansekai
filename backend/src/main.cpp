#include "ansekai/auth/deploy_keys.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/auth/second_factor.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/cache/routes.hpp"
#include "ansekai/content/routes.hpp"
#include "ansekai/game_mail/choices.hpp"
#include "ansekai/game_mail/post.hpp"
#include "ansekai/game_mail/routes.hpp"
#include "ansekai/game_mail/sender.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/core/crashes.hpp"
#include "ansekai/core/watchdog.hpp"
#include "ansekai/data/leases.hpp"
#include "ansekai/data/routes.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/db/migrations.hpp"
#include "ansekai/games/routes.hpp"
#include "ansekai/http/server.hpp"
#include "ansekai/jams/jams.hpp"
#include "ansekai/link/server.hpp"
#include "ansekai/logs/logs.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/mcp/mcp.hpp"
#include "ansekai/metrics/metrics.hpp"
#include "ansekai/network/copies.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/life.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/releases.hpp"
#include "ansekai/network/rollouts.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/updating.hpp"
#include "ansekai/oauth/oauth.hpp"
#include "ansekai/office/log.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/office/restore.hpp"
#include "ansekai/office/round.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/players/stopped.hpp"
#include "ansekai/plugins/routes.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/rooms/remote_data.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/rooms/watch.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/critical.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/notify.hpp"
#include "ansekai/site/operations.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/storage/objects.hpp"
#include "ansekai/storage/routes.hpp"
#include "ansekai/storage/storage.hpp"
#include "ansekai/usage/costs.hpp"
#include "ansekai/usage/member_store.hpp"
#include "ansekai/usage/spend.hpp"
#include "ansekai/usage/usage.hpp"
#include "ansekai/webtransport/server.hpp"
#include "ansekai/worlds/worlds.hpp"

#include <curl/curl.h>

#include <signal.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <exception>
#include <iostream>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using ansekai::http::Request;
using ansekai::http::Response;

constexpr std::chrono::seconds kTickPeriod(5);
constexpr std::chrono::hours kMigrationsWait(24); // A start without its migrations is no start, so it waits for whoever holds a table
constexpr std::chrono::minutes kMigrateStep(30);  // As a step of its own it waits this long, the server before it serves meanwhile
constexpr const char *kInstalledSettings = "/etc/ansekai/ansekai.env"; // Where install.sh puts them, root and the server read it
constexpr int kLastWriteTries = 4; // The writes at the stop, each a second apart
constexpr std::chrono::seconds kRoomsStopFor(20); // systemd waits 90 seconds for a stop, the last writes come after the rooms

// A build with a sanitizer has it, a normal build leaves it out
extern "C" int __lsan_do_recoverable_leak_check() __attribute__((weak));

namespace
{
    // A step of a tick that fails doesn't stop the others, a log line the database refuses must not keep usage from being written
    template <typename Step>
    void tick_step(const char *name, Step step)
    {
        try
        {
            step();
        }
        catch (const std::exception &error)
        {
            std::cerr << "tick failed at " << name << ": " << error.what() << std::endl;
        }
    }

    // Numbers and log lines that wait in memory, at the stop they get a few tries; usage goes first, it is what bills
    void write_waiting()
    {
        ansekai::usage::meter().flush(ansekai::db::thread_connection());
        ansekai::loops::flush_logs(ansekai::db::thread_connection());
        ansekai::rooms::flush_logs(ansekai::db::thread_connection());
    }

    // A thread that runs as long as the server. Nobody joins it: the server ends with std::_Exit, a stop writes what waits before that
    std::jthread &background(std::jthread thread)
    {
        static auto &threads = *new std::deque<std::jthread>;

        return threads.emplace_back(std::move(thread));
    }

    int usage()
    {
        std::cerr << "ansekai                       runs the server, its settings come from the environment\n"
                     "ansekai --migrate [folder]    brings the database to this build and ends, release.sh does it before a release takes over\n"
                     "ansekai --admin-code          prints a code for what waits on the admin side, for when its mail doesn't arrive\n"
                     "ansekai --undo ...            takes back what went or changed in a table of the main, it shows what it would do first and asks\n"
                     "ansekai --forget <account>    makes the log of changes forget an account that was deleted for its owner\n"
                     "ansekai --office              says which main this network has, as JSON\n"
                     "ansekai --gap                 on a main that was replaced: lists what was made there since the copy\n"
                     "ansekai --gap <file> [1,4]    on the main of now: says what of that list is missing here, and takes over the lines that are named\n"
                     "ansekai --after-restore       makes a database that came out of a copy ready for its first start, restore.sh does it with the server stopped\n"
                     "ansekai --objects             gives only the files of the store to ansekai-backup, for the last copy of a server that was stopped to be moved\n"
                     "ansekai --put-objects         takes the files of a copy from stdin into the store, restore.sh does it before the first start\n";

        return 2;
    }

    // Bring the database to the build of a folder while another one still serves, 0 when every migration of it ran
    int migrate_only(const std::string &folder)
    {
        try
        {
            ansekai::core::load_env_file(ANSEKAI_SOURCE_DIR "/.env");

            ansekai::core::Config config = ansekai::core::load_config();

            // A server that starts gives up sooner than an install, it can go on with the release it has
            const char *seconds = std::getenv("ANSEKAI_MIGRATE_SECONDS");

            ansekai::db::configure(config.database_url, std::chrono::seconds(config.database_timeout_seconds));

            return ansekai::db::migrate(folder, seconds != nullptr && *seconds != '\0' ? std::chrono::seconds(std::atoi(seconds)) : kMigrateStep) ? 0 : 1;
        }
        catch (const std::exception &error)
        {
            std::cerr << "the migrations failed: " << error.what() << std::endl;

            return 1;
        }
    }

    // Work of the installed program from a shell. systemd gives the server its settings, a shell has only the file they are in. Whoever runs this reads them, and
    // could change the database and open the files as well
    template <typename Work>
    int from_shell(const char *failed, Work work)
    {
        try
        {
            ansekai::core::load_env_file(kInstalledSettings);
            ansekai::core::load_env_file(ANSEKAI_SOURCE_DIR "/.env");

            return work(ansekai::core::load_config());
        }
        catch (const std::exception &error)
        {
            std::cerr << failed << ": " << error.what() << std::endl;

            return 1;
        }
    }

    // The same with the database of the server
    template <typename Work>
    int on_database(const char *failed, Work work)
    {
        return from_shell(failed, [&](const ansekai::core::Config &config)
        {
            if (config.database_url.empty())
            {
                std::cerr << "no DATABASE_URL, run it as root on the server: it reads " << kInstalledSettings << std::endl;
                return 1;
            }

            ansekai::db::configure(config.database_url, std::chrono::seconds(config.database_timeout_seconds));
            ansekai::site::secrets::configure(config.secret_key_path);

            return work(ansekai::db::thread_connection());
        });
    }

    // A code of the admin side without its mail
    int admin_code(ansekai::db::Database &database)
    {
        auto waiting = ansekai::site::critical::renew_code(database);

        if (!waiting)
        {
            std::cerr << "nothing on the admin side waits for a code, ask for one there first" << std::endl;
            return 1;
        }

        for (const std::string &line : waiting->words)
        {
            std::cout << line << "\n";
        }

        std::cout << "asked by " << waiting->account << " at " << waiting->asked_at << " UTC\n\ncode: " << waiting->code << "\ngood for " << waiting->minutes
                  << (waiting->minutes == 1 ? " minute" : " minutes") << ", the code of the mail stopped working" << std::endl;

        return 0;
    }

    int office_state(ansekai::db::Database &database)
    {
        std::cout << ansekai::office::papers::said(database).dump() << std::endl;

        return 0;
    }

    Response closed_response()
    {
        return {.status = 503, .body = R"({"error":"office","status":"closed"})"};
    }

    // Another machine is the main. This one only says so to whoever asks, until root makes something else of it: no job, no mail, no charge and no order. It
    // answers all the same, a server that is silent would be started again and again
    int serve_closed(const ansekai::core::Config &config, const std::string &why, sigset_t stop_signals)
    {
        ansekai::http::Server server({.address = config.address, .port = config.port, .socket_quiet = std::chrono::seconds(config.socket_quiet), .address_limit = config.address_limit,
                                      .tls_certificate = "", .tls_key = "", .tls_address = "", .tls_port = 0});

        server.router().set_gate([](const Request &) -> std::optional<Response> { return closed_response(); });

        std::jthread([stop_signals]
        {
            int received = 0;

            sigwait(&stop_signals, &received);
            std::_Exit(EXIT_SUCCESS);
        }).detach();

        std::cout << "closed on http://" << config.address << ":" << config.port << ", " << why << std::endl;
        server.run();

        return EXIT_FAILURE;
    }

    // Whose code ran when the server died. The code of a game it died with twice in a day rests here, and an account whose games did it three times with
    // all of its games, so a new game for every death gets nobody further. The admins hear of each death once
    void watch_deaths(const ansekai::core::Config &config)
    {
        namespace crashes = ansekai::core::crashes;

        auto deaths = crashes::watch((config.storage_path.empty() ? ANSEKAI_SOURCE_DIR "/storage" : config.storage_path) + ".crashes", ansekai::network::protocol::software());

        for (const crashes::Death &death : deaths)
        {
            if (!death.fresh)
            {
                continue;
            }

            std::cerr << "the server died while it worked for the game " << death.game << std::endl;
            ansekai::site::alerts::tell("The server died while code of a game ran",
                                        "The game " + death.game + (death.account.empty() ? "" : " of the account " + death.account) + ". " +
                                            (crashes::resting(death.game, death.account)
                                                 ? "It happened before, so its code rests on this server for a day or longer. The network page of the admin lets it run again"
                                                 : "If it happens again within a day its code rests on this server"));
        }
    }
} // namespace

int main(int argc, char **argv)
{
    std::vector<std::string> words(argv + 1, argv + argc);
    std::string option = words.empty() ? "" : words.front();

    if (words.size() == 1 && option == "--admin-code")
    {
        return on_database("no code", admin_code);
    }

    if (option == "--undo" || option == "--forget")
    {
        auto work = option == "--undo" ? ansekai::office::log::undo : ansekai::office::log::forget;

        return on_database("it stopped, run it again and it goes on with what is left", [&](ansekai::db::Database &database) { return work(database, {words.begin() + 1, words.end()}); });
    }

    if (words.size() == 1 && option == "--office")
    {
        return on_database("the office can't be read", office_state);
    }

    if (words.size() == 1 && option == "--after-restore")
    {
        return from_shell("the settings can't be read", [](const ansekai::core::Config &config) { return ansekai::office::restore::after(config, ANSEKAI_SOURCE_DIR "/migrations"); });
    }

    if (words.size() <= 3 && option == "--gap")
    {
        words.resize(3);

        return from_shell("the settings can't be read", [&](const ansekai::core::Config &config) { return ansekai::office::restore::gap(config, words[1], words[2]); });
    }

    if (words.size() == 1 && (option == "--objects" || option == "--put-objects"))
    {
        return from_shell("the files of the store", option == "--objects" ? ansekai::storage::objects::serve : ansekai::storage::objects::put);
    }

    // An option this build doesn't know must not start a server beside the one that runs
    if (!words.empty())
    {
        return option == "--migrate" && words.size() <= 2 ? migrate_only(words.size() == 2 ? words[1] : ANSEKAI_SOURCE_DIR "/migrations") : usage();
    }

    // Every thread made from here on leaves SIGTERM and SIGINT to the one that waits for them
    sigset_t stop_signals;

    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGTERM);
    sigaddset(&stop_signals, SIGINT);
    pthread_sigmask(SIG_BLOCK, &stop_signals, nullptr);

    try
    {
        ansekai::core::load_env_file(ANSEKAI_SOURCE_DIR "/.env");

        ansekai::core::Config config = ansekai::core::load_config();
        ansekai::http::set_frontend_secret(config.frontend_secret);

        // Its database may be half a copy, or the one of a server that runs somewhere else
        if (ansekai::network::life::set_aside(config))
        {
            return ansekai::network::life::kOver;
        }

        // Without it nobody is this machine: the setup can't open and a site that isn't public shows to no one
        if (config.frontend_secret.empty())
        {
            std::cerr << "ANSEKAI_FRONTEND_SECRET is empty: Caddy and the panel can't name their visitors, so no request is of this machine. install.sh writes it" << std::endl;
        }

        ansekai::office::papers::configure(config);
        ansekai::network::protocol::read_release(config.release_state_path);
        ansekai::network::updating::configure(config);
        ansekai::network::configure(config);

        // Must run before any thread touches curl
        curl_global_init(CURL_GLOBAL_DEFAULT);

        // systemd restarts the server when it hangs, from the start so slow migrations count as starting
        std::jthread watchdog_thread([&config](std::stop_token stop) { ansekai::core::watchdog::run(stop, config); });

        ansekai::db::configure(config.database_url, std::chrono::seconds(config.database_timeout_seconds));
        // PostgreSQL may restart with the server, like after an update of it, the start waits for it instead of failing at once
        ansekai::db::wait_for_database(std::chrono::seconds(config.database_wait_seconds));
        ansekai::site::secrets::configure(config.secret_key_path);

        // A machine that wakes up after another one took its place stops here, before it changes its database, opens a port or does one of its jobs
        ansekai::office::papers::start(ansekai::db::thread_connection());

        if (std::string why = ansekai::office::papers::closed(); !why.empty())
        {
            return serve_closed(config, why, stop_signals);
        }

        ansekai::db::run_migrations(ansekai::db::thread_connection(), ANSEKAI_SOURCE_DIR "/migrations", kMigrationsWait);
        ansekai::auth::load_plans(ansekai::db::thread_connection()); // First of all, the settings and the payments look plans up while they are read
        ansekai::site::set_second_step_required(config.admin_second_step);
        ansekai::site::secrets::seal_stored(ansekai::db::thread_connection());
        ansekai::site::load(ansekai::db::thread_connection());
        ansekai::network::start(ansekai::db::thread_connection(), config);

        // The server may live on another machine by now. Nothing was charged, sent or answered yet
        if (ansekai::network::life::over(ansekai::db::thread_connection()))
        {
            std::cout.flush();
            std::_Exit(ansekai::network::life::kOver);
        }

        ansekai::network::homes::load(ansekai::db::thread_connection());
        ansekai::office::round::begin(ansekai::db::thread_connection());
        ansekai::billing::configure(config);
        ansekai::usage::member_store::configure(config.usage_dollars_an_hour);
        ansekai::site::alerts::configure(config);
        ansekai::site::operations::configure(config);
        ansekai::metrics::configure(config);
        ansekai::site::alerts::started();

        // Whose code ran when the server died, the code of a game it died with twice rests
        watch_deaths(config);

        // Usage and logs of the whole network, a server keeps starting while the cluster is away
        ansekai::scylla::start(config, ANSEKAI_SOURCE_DIR "/cql");

        ansekai::storage::open(config.storage_path.empty() ? ANSEKAI_SOURCE_DIR "/storage" : config.storage_path);
        ansekai::cache::open(config.cache_path.empty() ? ANSEKAI_SOURCE_DIR "/cache" : config.cache_path, config.cache_memory);

        ansekai::link::SessionTable sessions;

        ansekai::http::Server server({.address = config.address,
                                      .port = config.port,
                                      .socket_quiet = std::chrono::seconds(config.socket_quiet),
                                      .address_limit = config.address_limit,
                                      .tls_certificate = config.tls_certificate,
                                      .tls_key = config.tls_key,
                                      .tls_address = config.link_address,
                                      .tls_port = config.tls_port});

        server.router().add("GET", "/api/hello", [](const Request &)
        {
            return Response{.body = R"({"message":"Hello from Ansekai"})"};
        });

        // Before setup only this machine is answered, a private site keeps the panel on it too
        // A main that just heard of a newer one does nothing anymore in its last moments
        server.router().set_gate([](const Request &request) -> std::optional<Response>
        {
            return ansekai::office::papers::is_closed() ? closed_response() : ansekai::site::gate(request);
        });

        ansekai::site::add_routes(server.router(), config);
        ansekai::site::add_user_routes(server.router());
        ansekai::site::add_doc_routes(server.router());
        ansekai::site::add_pre_registration_routes(server.router());
        ansekai::site::add_plan_request_routes(server.router());
        ansekai::jams::configure(config);
        ansekai::jams::add_routes(server.router());
        ansekai::site::add_status_routes(server.router());
        ansekai::site::add_numbers_routes(server.router());
        ansekai::site::add_observe_routes(server.router());
        ansekai::network::add_routes(server.router(), config);
        ansekai::network::releases::add_routes(server.router(), config);
        ansekai::network::copies::add_routes(server.router(), config);
        ansekai::network::life::add_routes(server.router());
        ansekai::network::rollouts::add_routes(server.router());
        ansekai::network::homes::add_routes(server.router());
        ansekai::office::papers::add_routes(server.router());
        ansekai::office::round::add_routes(server.router());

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
        ansekai::oauth::add_routes(server.router(), config);
        ansekai::mcp::add_routes(server.router());
        ansekai::billing::add_routes(server.router());
        ansekai::site::alerts::add_routes(server.router());
        ansekai::site::notify::add_routes(server.router());
        ansekai::site::operations::add_routes(server.router());
        ansekai::metrics::add_routes(server.router());
        ansekai::auth::second_factor::add_routes(server.router(), config);
        ansekai::games::add_routes(server.router());
        ansekai::players::add_routes(server.router(), config, sessions);
        ansekai::data::add_routes(server.router());
        ansekai::realtime::add_routes(server.router());
        ansekai::storage::add_routes(server.router());
        ansekai::storage::objects::add_routes(server.router(), config);
        ansekai::cache::add_routes(server.router());
        ansekai::content::add_routes(server.router());
        ansekai::game_mail::add_routes(server.router());
        ansekai::game_mail::add_choice_routes(server.router());
        ansekai::game_mail::post::add_routes(server.router());

        ansekai::usage::add_routes(server.router());
        ansekai::usage::costs::add_routes(server.router());
        ansekai::usage::member_store::add_routes(server.router());
        ansekai::plugins::add_routes(server.router());
        ansekai::loops::add_routes(server.router());
        ansekai::rooms::add_routes(server.router(), config, sessions);
        ansekai::worlds::add_routes(server.router());

        // What does harm on the admin side waits for its code. A route of it nobody decided about ends the start here
        ansekai::site::critical::check_routes(server.router());
        server.router().set_guard(ansekai::site::critical::guard);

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
                            ansekai::storage::open_tunnel,
                            [](const ansekai::http::Request &request, std::string &game_id) { return ansekai::rooms::socket_accept_quick(request, game_id); },
                            [](const std::string &game_id, std::string_view message, bool binary)
                            { return game_id.starts_with(ansekai::rooms::kSocketPrefix) ? ansekai::rooms::socket_quick(game_id, message, binary) : std::nullopt; },
                            [](const std::string &, std::string_view message, bool binary) { return ansekai::rooms::socket_refusal(message, binary); },
                            ansekai::players::game_of_key,
                            ansekai::rooms::game_of_socket});

        // What the last run left in the database comes before the first port: a member that brings the changes of a player finds the lease of its room,
        // and a room that opens now is not one of those that ended with the last run
        ansekai::data::leases::load(ansekai::db::thread_connection());
        ansekai::rooms::forget_lost(ansekai::db::thread_connection());

        ansekai::link::Server link({.address = config.link_address, .tcp_port = config.tcp_port, .udp_port = config.udp_port, .address_limit = config.address_limit},
                                   sessions,
                                   {[](const std::string &game_id, std::string_view transport, std::string_view ip, const std::shared_ptr<ansekai::realtime::Channel> &channel, std::string_view message)
                                    {
                                        // A session of a room was opened with its ticket, everything else belongs to the modules of a game
                                        return game_id.starts_with(ansekai::rooms::kSocketPrefix) ? ansekai::rooms::link_message(game_id, channel, message)
                                                                                                  : ansekai::players::link_call(game_id, transport, ip, channel, message);
                                    },
                                    [](const std::string &game_id, std::string_view message)
                                    { return game_id.starts_with(ansekai::rooms::kSocketPrefix) ? ansekai::rooms::link_quick(game_id, message) : std::nullopt; },
                                    [](const std::string &game_id, std::string_view message)
                                    { return game_id.starts_with(ansekai::rooms::kSocketPrefix) ? ansekai::rooms::link_turn(message) : ansekai::link::Turn::Ordered; },
                                    [](const std::string &, std::string_view message) { return ansekai::rooms::link_refusal(message); }});

        std::unique_ptr<ansekai::webtransport::Server> webtransport;

        // An error from here on ends the process at once: the threads below never end, waiting for them would leave a server that does nothing
        try
        {
            background(std::jthread([&link]
            {
                try
                {
                    link.run();
                }
                catch (const std::exception &error)
                {
                    std::cerr << "link server failed: " << error.what() << std::endl;
                }
            }));

            // Rooms in browsers over WebTransport, on UDP with the certificate of TLS
            // It listens where the other ports of game clients do, the address of the server itself can stay on this machine behind a proxy
            if (!config.tls_certificate.empty() && config.webtransport_port != 0)
            {
                try
                {
                    webtransport = std::make_unique<ansekai::webtransport::Server>(
                        ansekai::webtransport::Options{.address = config.link_address, .port = config.webtransport_port, .certificate = config.tls_certificate, .key = config.tls_key,
                                                       .address_limit = config.address_limit, .files = ansekai::storage::open_tunnel});
                    std::cout << "webtransport on udp " << config.link_address << ":" << config.webtransport_port << std::endl;
                }
                catch (const std::exception &error)
                {
                    std::cerr << "webtransport failed: " << error.what() << std::endl;
                }
            }

            // Other members call this server over TCP and QUIC on the peer port, HTTP stays open for them too
            background(std::jthread([&config, &server]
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
            }));

            background(std::jthread([&config, &server]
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
            }));

            background(std::jthread([&webtransport]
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
            }));

            // Every server tells what the accounts keep on it and learns what they keep elsewhere
            // and holds back its games that used what their overage limits allow
            background(std::jthread([&config](std::stop_token stop) { ansekai::usage::share(stop, std::chrono::seconds(config.spend_check_seconds)); }));

            // The main finishes games whose home didn't answer at once
            background(std::jthread([](std::stop_token stop) { ansekai::network::homes::run(stop); }));

            // The main takes every release it signs to its nodes
            background(std::jthread([&config](std::stop_token stop) { ansekai::network::rollouts::run(stop, config); }));

            // Another machine may be the main by now, and one that came back out of a copy catches up with what it missed
            background(std::jthread([](std::stop_token stop) { ansekai::office::round::run(stop); }));

            // Members of the network watch each other, a server that isn't in one yet waits inside
            background(std::jthread([&config]
            {
                try
                {
                    ansekai::network::gossip::run(config);
                }
                catch (const std::exception &error)
                {
                    std::cerr << "gossip failed: " << error.what() << std::endl;
                }
            }));

            ansekai::loops::resume(ansekai::db::thread_connection());

            // Plans paid through Paddle, the main keeps them right and charges the use of a month that ended
            background(std::jthread([](std::stop_token stop) { ansekai::billing::run(stop); }));
            background(std::jthread([](std::stop_token stop) { ansekai::site::operations::run(stop); }));

            // Game jams that are over give nothing any more, and their people hear of the end before it
            background(std::jthread([](std::stop_token stop) { ansekai::jams::run(stop); }));

            // Mails to accounts go out in the background, none while the mail server isn't set
            ansekai::mail::configure(config);
            background(std::jthread([](std::stop_token stop) { ansekai::mail::run(stop); }));

            // Mails of games to their players go out beside them, through the mail accounts of their developers
            ansekai::game_mail::configure(config);
            auto &mail_thread = background(std::jthread([](std::stop_token stop) { ansekai::game_mail::run(stop); }));

            // Those from addresses of ours go to Amazon, only from the main
            ansekai::game_mail::post::configure(config);
            background(std::jthread([](std::stop_token stop) { ansekai::game_mail::post::run(stop); }));

            // Problems of the servers reach the admins, a node tells the main
            background(std::jthread([](std::stop_token stop) { ansekai::site::alerts::run(stop); }));

            // A point of the graphs every minute
            background(std::jthread([](std::stop_token stop) { ansekai::metrics::run(stop); }));

            // What changes in the accounts, plans and payments of a main stands in its log for a week
            background(std::jthread([&config](std::stop_token stop) { ansekai::office::log::run(stop, config); }));

            // The main counts the minutes of every region for the status of the landing
            background(std::jthread([&config](std::stop_token stop) { ansekai::site::run_status(stop, std::chrono::seconds(config.status_minute_seconds)); }));

            // The bot of the alerts links the Telegram of developers
            background(std::jthread([](std::stop_token stop) { ansekai::site::notify::run_telegram(stop); }));

            // This server may be brought back on another machine while this one was only cut off
            background(std::jthread([&config](std::stop_token stop) { ansekai::network::life::run(stop, std::chrono::seconds(config.life_check_seconds)); }));

            // Matching, and rooms that run on other servers than their games
            background(std::jthread([](std::stop_token stop) { ansekai::rooms::network::run(stop); }));

            // Rooms of games of other servers send their writes and keep their copies fresh
            background(std::jthread([](std::stop_token stop) { ansekai::rooms::remote_data::run(stop); }));

            // The homes of games tell the servers of their rooms what changed in the copies they keep
            background(std::jthread([](std::stop_token stop) { ansekai::rooms::watch::run(stop); }));

            // Bytes of deleted files leave the disk, a compaction of the store holds up nothing else here
            background(std::jthread([&config](std::stop_token stop)
                                        { ansekai::storage::run(stop, std::chrono::seconds(config.keep_deleted_seconds), std::chrono::seconds(config.file_check_seconds)); }));

            // Keys of the cache that ran out and their objects on the disk
            background(std::jthread([](std::stop_token stop) { ansekai::cache::run(stop); }));

            // Numbers of the last seconds are lost in a crash, the database doesn't pay for every message
            auto &ticker_thread = background(std::jthread([&config](std::stop_token stop)
            {
                std::mutex mutex;
                std::condition_variable_any wake;
                std::unique_lock lock(mutex);
                std::chrono::seconds guest_sweep(config.guest_sweep_seconds);
                auto guests_swept = std::chrono::steady_clock::now() - guest_sweep;

                while (!wake.wait_for(lock, stop, kTickPeriod, [] { return false; }))
                {
                    tick_step("jobs", [] { ansekai::plugins::run_due_jobs(); });
                    tick_step("memory", []
                    {
                        ansekai::loops::meter_memory();
                        ansekai::rooms::meter_memory();
                    });
                    tick_step("cache", []
                    {
                        if (ansekai::cache::keeps_promises())
                        {
                            ansekai::site::alerts::clear("cache memory");
                            return;
                        }

                        ansekai::site::alerts::raise("cache memory", "The cache of " + ansekai::site::settings()->node_name + " is too small for its plans",
                                                     "The accounts here have less of it than their plans say, give it more with ANSEKAI_CACHE_MEMORY");
                    });
                    tick_step("updating", [] { ansekai::network::updating::refresh(ansekai::rooms::running()); });
                    tick_step("usage", [] { ansekai::usage::meter().flush(ansekai::db::thread_connection()); });
                    tick_step("loop logs", [] { ansekai::loops::flush_logs(ansekai::db::thread_connection()); });
                    tick_step("room logs", [] { ansekai::rooms::flush_logs(ansekai::db::thread_connection()); });

                    // Every server deletes the guests of the games it holds, the games that turned it on, and its log lines past 30 days
                    if (std::chrono::steady_clock::now() - guests_swept >= guest_sweep)
                    {
                        guests_swept = std::chrono::steady_clock::now();
                        tick_step("guests", [&]
                        {
                            // Those that are left go with the next tick, the other steps come between
                            if (!ansekai::players::delete_idle_guests(ansekai::db::thread_connection()))
                            {
                                guests_swept -= guest_sweep;
                            }
                        });
                        tick_step("old logs", [] { ansekai::logs::sweep(ansekai::db::thread_connection()); });
                        tick_step("old days", [] { ansekai::usage::costs::sweep(ansekai::db::thread_connection()); });
                    }

                    if (stop.stop_requested())
                    {
                        break;
                    }
                }
            }));

            // systemd stops the server with SIGTERM: what waits in memory is written once more, then it goes at once
            // A request that runs at that moment ends with its connection, the client or a proxy in front tries it again
            background(std::jthread([&ticker_thread, &mail_thread, stop_signals]
            {
                int received = 0;

                sigwait(&stop_signals, &received);
                std::cerr << "stopping on " << (received == SIGTERM ? "SIGTERM" : "SIGINT") << std::endl;

                // It takes no new mails from here on. The ones on their way have the time the rooms need, what became of them is written down before the end:
                // a mail that nobody knows about would go out once more after the next start
                mail_thread.request_stop();
                ansekai::game_mail::post::close_door();

                // Rooms end like they would on their own: their code saves what it holds in stop, the homes hear that they ended
                ansekai::rooms::stop_all(kRoomsStopFor);
                ansekai::rooms::network::send_beats_now();

                ticker_thread.request_stop();
                ticker_thread.join();

                // What waits goes back when a write fails, a database that blinked a moment ago gets a few more tries
                for (int attempt = 1;; attempt++)
                {
                    try
                    {
                        write_waiting();
                        break;
                    }
                    catch (const ansekai::db::DatabaseError &error)
                    {
                        if (!error.passes() || attempt == kLastWriteTries)
                        {
                            std::cerr << "the last write failed: " << error.what() << std::endl;
                            break;
                        }

                        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
                    }
                    catch (const std::exception &error)
                    {
                        std::cerr << "the last write failed: " << error.what() << std::endl;
                        break;
                    }
                }

                // Rooms of games on other servers send their last changes and give the data of their players back
                ansekai::rooms::remote_data::flush_all();

                // A home that started again at the same moment, like in an update of the whole network, hears now what the rooms used last
                ansekai::rooms::network::send_beats_now();
                ansekai::site::alerts::stopping();
                mail_thread.join();
                ansekai::game_mail::post::wait_until_quiet();

                // The mails that were still on their way cost something too
                try
                {
                    ansekai::usage::meter().flush(ansekai::db::thread_connection());
                }
                catch (const std::exception &error)
                {
                    std::cerr << "the last mails couldn't be counted: " << error.what() << std::endl;
                }

                // The other threads still run, so the process goes without destructors, a sanitizer looks for leaks before that
                if (__lsan_do_recoverable_leak_check != nullptr)
                {
                    __lsan_do_recoverable_leak_check();
                }

                std::cout.flush();
                std::_Exit(EXIT_SUCCESS);
            }));

            std::cout << "listening on http://" << config.address << ":" << config.port << std::endl;

            server.run();

            throw std::runtime_error("the server doesn't listen anymore");
        }
        catch (const std::exception &error)
        {
            std::cerr << "the server ends: " << error.what() << std::endl;
            std::cout.flush();
            std::_Exit(EXIT_FAILURE);
        }
    }
    catch (const std::exception &error)
    {
        std::cerr << "startup failed: " << error.what() << std::endl;
        return EXIT_FAILURE;
    }
}
