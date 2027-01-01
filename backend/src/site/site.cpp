#include "ansekai/site/site.hpp"

#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/codes.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/auth/second_factor.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/game_mail/post.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/http/server.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/site/critical.hpp"
#include "ansekai/site/hero.hpp"
#include "ansekai/site/secrets.hpp"

#include <nlohmann/json.hpp>
#include <openssl/crypto.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <mutex>
#include <string_view>

/**
 * Usings
 */
using ansekai::core::Config;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::site::Settings;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kSessionCookie = "ansekai_session";
constexpr std::string_view kAdminHeader = "X-Ansekai-Admin";   // The admin side sends its path, a guess of the routes alone gets nowhere
constexpr std::size_t kMinUsername = 3;
constexpr std::size_t kMaxUsername = 32;
constexpr std::size_t kMinPassword = 8;
constexpr std::size_t kMaxPassword = 128;
constexpr std::size_t kMaxContent = 120 * 1024;
constexpr std::size_t kAdminPathBytes = 8; // 16 letters of hex

// A private site still serves the games that run on it, their clients come from everywhere
constexpr std::size_t kMaxDocsUrl = 300; // An address of a setting, the docs or the heartbeat
constexpr int kSiteWait = 10;   // Seconds a flood waits, long enough to stop it and short enough that a person who hit it hardly notices
constexpr int kAuthWait = 120;  // Sign ins wait longer, a guess at passwords gets 30 tries every few minutes
constexpr std::array<std::string_view, 11> kAuthPaths = {"/api/auth/login", "/api/auth/register", "/api/auth/forgot", "/api/auth/reset", "/api/account/email", "/api/setup",
                                                         "/api/admin/second-factor", "/api/admin/unlock", "/api/admin/confirm", "/api/admin/alerts/test", "/oauth/"};
constexpr std::array<std::string_view, 10> kGamePaths = {"/api/players/", "/api/link/", "/api/data/", "/api/realtime/", "/api/plugins/call", "/api/storage/", "/api/socket",
                                                         "/api/rooms/", "/api/cache/", "/api/content"};

namespace
{
    std::mutex mutex;
    std::atomic<bool> second_step{true}; // Does every admin need one
    std::shared_ptr<const Settings> current = std::make_shared<Settings>();

    bool loopback(std::string_view address)
    {
        return address.starts_with("127.") || address == "::1" || address.starts_with("::ffff:127.");
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    bool valid_username(std::string_view name)
    {
        return name.size() >= kMinUsername && name.size() <= kMaxUsername &&
               std::ranges::all_of(name, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || letter == '_' || letter == '-' || letter == '.'; });
    }

    bool known_language(std::string_view language)
    {
        return language == "en" || language == "tr";
    }

    json settings_json(const Settings &settings, bool local)
    {
        return {{"setup", settings.setup_done},
                {"local", local},
                {"language", settings.language},
                {"public", settings.is_public},
                {"landing", settings.landing},
                {"signIn", settings.sign_in},
                {"signUp", settings.sign_up},
                {"role", settings.role},
                {"unlimited", settings.unlimited},
                {"preRegistration", settings.pre_registration},
                {"planRequests", settings.plan_requests},
                {"readyMail", ansekai::game_mail::post::open()},
                {"docsUrl", settings.docs_url},
                {"legal", ansekai::core::parse_json(settings.legal)},
                {"content", ansekai::core::parse_json(settings.content)},
                {"hero", ansekai::site::hero::shown()},
                {"plans", ansekai::auth::plans_json(ansekai::auth::sold_plans())}};
    }

    // The regions of the network for the landing: how many servers and how many of them answer
    // A visitor pings the probe of each region itself, an empty probe is this server
    Response regions(const Request &)
    {
        return {.body = json{{"regions", ansekai::rooms::network::regions(ansekai::db::thread_connection())}}.dump()};
    }

    // The frontend asks this for every visitor, one it must turn away only learns that much
    Response site_info(const Config &config, const Request &request)
    {
        auto settings = ansekai::site::settings();
        bool local = ansekai::site::is_local(request);

        // A node has no site at all, the frontend on it only needs to know that much
        if (settings->setup_done && settings->role == "node")
        {
            return {.body = json{{"setup", true}, {"local", local}, {"public", false}, {"role", "node"}}.dump()};
        }

        if (!local && (!settings->setup_done || !settings->is_public))
        {
            return {.body = json{{"setup", settings->setup_done}, {"local", false}, {"public", false}}.dump()};
        }

        json answer = settings_json(*settings, local);

        if (!settings->setup_done)
        {
            answer["setupToken"] = !config.setup_token.empty();
        }

        return {.body = answer.dump()};
    }

    Response setup(const Config &config, const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        // The gate already sent everyone else away, this only stands in case it ever doesn't
        if (ansekai::site::settings()->setup_done || !ansekai::site::is_local(request))
        {
            return error_response(404, "not_found");
        }

        if (!config.setup_token.empty() && !ansekai::auth::same_text(text_field(body, "token"), config.setup_token))
        {
            return error_response(403, "wrong_setup_token");
        }

        std::string role = body.contains("role") ? text_field(body, "role") : "main";

        if (role == "node")
        {
            return known_language(text_field(body, "language")) ? ansekai::network::setup_node(body, config) : error_response(400, "invalid_request");
        }

        if (role != "main" || (body.contains("region") && ansekai::network::clean_region(text_field(body, "region")).empty()))
        {
            return error_response(400, body.contains("region") ? "invalid_region" : "invalid_request");
        }

        std::string username = text_field(body, "username");
        std::string password = text_field(body, "password");
        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));
        std::string language = text_field(body, "language");
        auto is_public = body.find("public");
        auto landing = body.find("landing");
        auto unlimited = body.find("unlimited"); // Can be left out, plans then work as usual
        auto takes_games = body.find("takesGames"); // And so can this, new games open on this server then

        if (!valid_username(username))
        {
            return error_response(400, "invalid_username");
        }

        if (password.size() < kMinPassword || password.size() > kMaxPassword)
        {
            return error_response(400, "invalid_password");
        }

        // The admin gets the mails of the site and buys plans through Paddle, both need an email
        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        if (!known_language(language) || is_public == body.end() || !is_public->is_boolean() || landing == body.end() || !landing->is_boolean() ||
            (unlimited != body.end() && !unlimited->is_boolean()) || (takes_games != body.end() && !takes_games->is_boolean()))
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        Transaction transaction(database);

        // Two windows of the setup can't both win
        auto rows = database.query("UPDATE site_settings SET setup_done = true, language = $1, public = $2, landing = $3, admin_path = $4, unlimited = $5 "
                                   "WHERE setup_done = false RETURNING id",
                                   {language, is_public->get<bool>() ? "true" : "false", landing->get<bool>() ? "true" : "false",
                                    ansekai::auth::random_token(kAdminPathBytes), unlimited != body.end() && unlimited->get<bool>() ? "true" : "false"});

        if (rows.empty())
        {
            return error_response(404, "not_found");
        }

        auto admin = ansekai::auth::create_admin(database, username, password);

        if (!admin)
        {
            return error_response(409, "username_taken");
        }

        ansekai::network::create(database, config, text_field(body, "region"), takes_games == body.end() || takes_games->get<bool>());
        transaction.commit();
        ansekai::site::load(database);

        // The email is only kept once its code comes back, a server without a mail server writes the code in its log
        auto ticket = ansekai::auth::send_code(database, ansekai::auth::codes::kEmail, {email, admin->id, "", "", admin->access_epoch});
        Response response = ansekai::auth::signed_in(config, *admin, 201);
        json answer = ansekai::core::parse_json(response.body);

        if (answer.is_object())
        {
            answer["code"] = {{"ticket", ticket}, {"email", email}};
            response.body = answer.dump();
        }

        return response;
    }

    Response admin_state(const Request &request)
    {
        auto admin = ansekai::site::admin_before_second_step(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        // The panel shows nothing but the setup of the second step while this is false
        bool with_second = !second_step.load() || ansekai::auth::second_factor::required(ansekai::db::thread_connection(), admin->id);

        // An admin that has everything but didn't open the admin side with this session yet learns what to give for it, and nothing about the server
        if (with_second && !ansekai::site::admin_of(request))
        {
            return {.body = ansekai::site::critical::locked_state(request, *admin).dump()};
        }

        auto settings = ansekai::site::settings();
        json body = settings_json(*settings, ansekai::site::is_local(request));

        body["locked"] = false;
        body["secondStep"] = with_second;
        body["gate"] = second_step.load(); // Without the second step nothing is locked and nothing asks for a code

        body["adminPath"] = settings->admin_path;
        body["plans"] = ansekai::auth::plans_json(ansekai::auth::living_plans()); // The admin gives those too that nobody can buy
        body["region"] = settings->region;
        body["nodeName"] = settings->node_name;
        body["heartbeatUrl"] = settings->heartbeat_url;

        // The others know this server by its name, so it only changes while there are no others
        body["nameLocked"] = !ansekai::db::thread_connection().query("SELECT 1 FROM network_members WHERE name <> $1 LIMIT 1", {settings->node_name}).empty();

        return {.body = body.dump()};
    }

    // An address on the web of a setting, empty clears it and left out keeps the current one, nothing when it can't be one
    std::optional<std::string> web_address(const json &body, const char *name, const std::string &current)
    {
        auto field = body.find(name);

        if (field == body.end())
        {
            return current;
        }

        if (!field->is_string())
        {
            return std::nullopt;
        }

        std::string address = field->get<std::string>();
        bool web = address.starts_with("https://") || address.starts_with("http://");

        if (address.size() > kMaxDocsUrl || (!address.empty() && !web) || address.find_first_of(" \t\r\n<>\"") != std::string::npos)
        {
            return std::nullopt;
        }

        return address;
    }

    // Who sells through this site: the legal pages name it, Paddle wants to see it before it sells
    Response admin_legal(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string name = text_field(body, "name");
        std::string address = text_field(body, "address");
        std::string country = text_field(body, "country");
        std::string email = text_field(body, "email");
        std::string normalized = ansekai::auth::normalize_email(email);

        if (name.size() > 200 || address.size() > 500 || country.size() > 80 || (!email.empty() && normalized.empty()))
        {
            return error_response(400, "invalid_legal");
        }

        auto &database = ansekai::db::thread_connection();
        json legal = {{"name", name}, {"address", address}, {"country", country}, {"email", normalized}};

        database.query("UPDATE site_settings SET legal = $1::jsonb", {legal.dump()});
        ansekai::site::load(database);

        return {.body = json{{"legal", legal}}.dump()};
    }

    Response admin_settings(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string language = text_field(body, "language");
        std::array<const char *, 4> switches = {"public", "landing", "signIn", "signUp"};

        for (const char *name : switches)
        {
            if (!body.contains(name) || !body[name].is_boolean())
            {
                return error_response(400, "invalid_request");
            }
        }

        // Left out keeps what there is
        bool was_unlimited = ansekai::site::settings()->unlimited;
        auto unlimited = body.find("unlimited");

        if (!known_language(language) || (unlimited != body.end() && !unlimited->is_boolean()))
        {
            return error_response(400, "invalid_request");
        }

        bool everyone = unlimited != body.end() ? unlimited->get<bool>() : was_unlimited;
        auto pre_registration = body.find("preRegistration");

        if (pre_registration != body.end() && !pre_registration->is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        bool waitlist = pre_registration != body.end() ? pre_registration->get<bool>() : ansekai::site::settings()->pre_registration;

        // The docs and the heartbeat are pages on the web or nothing, left out keeps what there is
        auto docs_url = web_address(body, "docsUrl", ansekai::site::settings()->docs_url);
        auto heartbeat_url = web_address(body, "heartbeatUrl", ansekai::site::settings()->heartbeat_url);

        if (!docs_url)
        {
            return error_response(400, "invalid_docs_url");
        }

        if (!heartbeat_url)
        {
            return error_response(400, "invalid_heartbeat_url");
        }

        auto flag = [&body](const char *name) { return std::string(body[name].get<bool>() ? "true" : "false"); };
        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET language = $1, public = $2, landing = $3, sign_in = $4, sign_up = $5, unlimited = $6, pre_registration = $7, docs_url = $8, "
                       "heartbeat_url = $9",
                       {language, flag("public"), flag("landing"), flag("signIn"), flag("signUp"), everyone ? "true" : "false", waitlist ? "true" : "false", *docs_url,
                        *heartbeat_url});
        ansekai::site::load(database);

        if (everyone != was_unlimited)
        {
            // Every account has another plan now: the loops here follow it, the homes hear it from the jobs that deliver accounts
            // Games above the limit of a plan that came back are locked, and the ones of a site that lifted every limit let go, like after any change of a plan
            for (const auto &row : database.query("UPDATE users SET account_revision = account_revision + 1 RETURNING id::text"))
            {
                ansekai::games::enforce_game_limit(database, *row[0]);
                ansekai::loops::apply_plan(*row[0]);
            }
        }

        return {.body = "{}"};
    }

    Response admin_content(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("content") || !body["content"].is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string content = body["content"].dump();

        if (content.size() > kMaxContent)
        {
            return error_response(413, "content_too_large");
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET content = $1::jsonb", {content});
        ansekai::site::load(database);

        return {.body = "{}"};
    }

    std::atomic<int> site_limit{3000};
    std::atomic<int> auth_limit{30};
    std::string public_origin; // Set once before the server answers

    // https://example.com of https://example.com/panel
    std::string origin_of(std::string_view url)
    {
        std::size_t scheme = url.find("://");
        std::size_t path = scheme == std::string_view::npos ? std::string_view::npos : url.find('/', scheme + 3);
        std::string origin(url.substr(0, path));

        std::ranges::transform(origin, origin.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

        return origin;
    }

    // A request with the session that another site started: SameSite lets a site under the same domain through, a game on a node of it or a page
    // that came as a file. A browser names the page that sent it, a program without one names none and has no session either
    bool foreign_session(const Request &request)
    {
        if (request.method == "GET" || request.method == "HEAD" || request.method == "OPTIONS" || request.cookie(kSessionCookie).empty())
        {
            return false;
        }

        std::string_view origin = request.header("Origin");

        return !origin.empty() && origin_of(origin) != public_origin;
    }

    // A minute of one address: a sign in hashes a password or mails a code, so it has a limit of its own and waits longer
    // The panel loads pages ahead and its graphs ask again and again, a person never reaches the limit of the site, only a flood does
    std::optional<Response> limited(const Request &request)
    {
        static ansekai::limits::Limiter limiter;
        bool auth = std::ranges::any_of(kAuthPaths, [&request](std::string_view path) { return request.path.starts_with(path); });
        ansekai::limits::Policy policy;

        policy.rules.push_back({ansekai::limits::Scope::SameIp, 60, auth ? auth_limit.load() : site_limit.load(), auth ? kAuthWait : kSiteWait});


        auto verdict = limiter.check(auth ? "site:auth" : "site", policy, request.peer);

        if (verdict.status == 0)
        {
            return std::nullopt;
        }

        Response response = error_response(verdict.status, verdict.code);

        if (verdict.retry_after > 0)
        {
            response.body = json{{"error", verdict.code}, {"retryAfter", verdict.retry_after}}.dump();
            response.headers.emplace_back("Retry-After", std::to_string(verdict.retry_after));
        }

        return response;
    }
} // namespace

/**
 * Read the settings from the database
 */
void ansekai::site::load(db::Database &database)
{
    // One after the other: a look from before a change never replaces the one from after it
    static std::mutex loading;
    std::scoped_lock turn(loading);
    auto rows = database.query("SELECT setup_done, language, public, landing, sign_in, sign_up, admin_path, content::text, role, network_id, network_secret, node_name, gossip_key, region, ticket_public, ticket_private, certificate, member_secret, unlimited, pre_registration, "
                               "peer_transport, docs_url, heartbeat_url, legal::text, paddle_environment, alerts::text, payments_enabled, payments_note, plan_requests, member_private, member_public, trials::text, prices::text, scylla_user, scylla_password FROM site_settings");

    if (rows.empty())
    {
        return;
    }

    const auto &row = rows.front();
    auto loaded = std::make_shared<Settings>(Settings{*row[0] == "t", *row[1], *row[2] == "t", *row[3] == "t", *row[4] == "t", *row[5] == "t", *row[6], *row[7],
                                                           *row[8], *row[9], secrets::open(*row[10]), *row[11], secrets::open(*row[12]), *row[13], *row[14], secrets::open(*row[15]), *row[16], secrets::open(*row[17])});

    loaded->unlimited = *row[18] == "t";
    loaded->pre_registration = *row[19] == "t";
    loaded->peer_transport = *row[20];
    loaded->docs_url = *row[21];
    loaded->heartbeat_url = *row[22];
    loaded->legal = *row[23];
    loaded->paddle_environment = *row[24];
    loaded->alerts = secrets::open_alerts(*row[25]);
    loaded->payments_enabled = *row[26] == "t";
    loaded->payments_note = *row[27];
    loaded->plan_requests = *row[28] == "t";
    loaded->member_private = secrets::open(*row[29]);
    loaded->member_public = *row[30];
    loaded->trials = *row[31];
    loaded->prices = *row[32];
    loaded->scylla_user = *row[33];
    loaded->scylla_password = secrets::open(*row[34]);

    ansekai::network::peers::set_transport(ansekai::network::peers::transport_from(loaded->peer_transport).value_or(ansekai::network::peers::Transport::Http));

    // Only the main decides it, a node learns the plan of every account from the main
    ansekai::auth::set_everyone_unlimited(loaded->unlimited && loaded->role == "main");

    hero::load(database);

    std::scoped_lock lock(mutex);

    current = std::move(loaded);
}

/**
 * The admin that knows the path of the admin side and opened it, everyone else sees a missing page
 */
std::optional<ansekai::auth::User> ansekai::site::admin_of(const Request &request)
{
    auto admin = admin_before_unlock(request);

    if (admin && second_step.load() && !ansekai::auth::admin_session(ansekai::db::thread_connection(), request.cookie(kSessionCookie)).open)
    {
        return std::nullopt;
    }

    return admin;
}

/**
 * The admin that knows the path and has a second step, before its session opened the admin side
 */
std::optional<ansekai::auth::User> ansekai::site::admin_before_unlock(const Request &request)
{
    auto admin = admin_before_second_step(request);

    if (admin && second_step.load() && !ansekai::auth::second_factor::required(ansekai::db::thread_connection(), admin->id))
    {
        return std::nullopt;
    }

    return admin;
}

/**
 * Turn the second step of admins on or off
 */
void ansekai::site::set_second_step_required(bool required)
{
    second_step.store(required);
}

/**
 * Does every admin need a second step
 */
bool ansekai::site::second_step_required()
{
    return second_step.load();
}

/**
 * The admin that knows the path, with or without a second step
 */
std::optional<ansekai::auth::User> ansekai::site::admin_before_second_step(const Request &request)
{
    auto settings = ansekai::site::settings();
    std::string_view path = request.header(kAdminHeader);

    if (!settings->setup_done || settings->admin_path.empty() || path.size() != settings->admin_path.size() ||
        CRYPTO_memcmp(path.data(), settings->admin_path.data(), path.size()) != 0)
    {
        return std::nullopt;
    }

    auto user = ansekai::auth::request_user(request);

    return user && user->is_admin ? user : std::nullopt;
}

/**
 * Get the settings that are in memory
 */
std::shared_ptr<const Settings> ansekai::site::settings()
{
    std::scoped_lock lock(mutex);

    return current;
}

/**
 * Did the request come from this machine
 */
bool ansekai::site::is_local(const Request &request)
{
    // The peer is the visitor Caddy or the panel named already. A connection of this machine without the secret of the frontend isn't this machine:
    // a proxy that passes headers on, like next start or an nginx of its own, would make every visitor of the internet look local
    return loopback(request.peer) && ansekai::http::from_frontend(request.peer, request);
}

/**
 * Answer a request that this server doesn't show to its sender
 */
std::optional<Response> ansekai::site::gate(const Request &request)
{
    auto current = settings();
    bool game = std::ranges::any_of(kGamePaths, [&request](std::string_view path) { return request.path.starts_with(path); });
    bool network = request.path.starts_with("/api/network/");
    // The links in mails: whoever got one opens it, also while the site itself is closed
    bool choices = request.path == "/api/mail/choices" || request.path == "/api/mail/tester";

    // /metrics asks for a token or for this machine itself, on every role. The files of the store ask for the token of ansekai-backup
    if (request.path == "/metrics" || request.path == "/objects" || request.path == "/objects/bytes")
    {
        return std::nullopt;
    }

    if (foreign_session(request))
    {
        return error_response(403, "foreign_origin");
    }

    // A request of the panel names its game once: a key or a ticket checked for one game never lets a handler work on another
    if ((request.path == "/api/game" || request.path.starts_with("/api/game/")) && ansekai::network::homes::games_differ(request))
    {
        return error_response(400, "game_mismatch");
    }

    // One address can't flood the site: games follow the limits their developers set, members sign their calls, the panel on this machine is itself
    // The frontend asks /api/site before every page it shows, a refusal there would show a visitor the page of a closed site
    if (!game && !network && !is_local(request) && request.path != "/api/site")
    {
        if (auto refused = limited(request))
        {
            return refused;
        }
    }

    // A call between servers in a format this build doesn't read gets a clear answer, not a guess at what it meant.
    // A call that names no format is judged by its signature: the calls of members and release.sh never named one
    if ((network || !request.header("X-Ansekai-Ticket").empty()) && !request.header(ansekai::network::protocol::kHeader).empty() &&
        !ansekai::network::protocol::readable(ansekai::network::protocol::of(request)))
    {
        return ansekai::http::Response{.status = 426,
                                       .body = json{{"error", "protocol_unsupported"},
                                                    {"protocol", {{"oldest", ansekai::network::protocol::kOldest}, {"newest", ansekai::network::protocol::kNewest}}}}
                                                   .dump()};
    }

    // A node runs games and talks to its network, there is no panel on it even for this machine
    // Only the panel of the main reaches the routes of games here, with a ticket it signed
    if (current->setup_done && current->role == "node")
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        bool panel = (request.path == "/api/game" || request.path.starts_with("/api/game/")) && ticket &&
                     ticket->game == ansekai::network::homes::request_game(request);

        return game || network || choices || panel || request.path == "/api/site" ? std::nullopt : std::optional(error_response(404, "not_found"));
    }

    // A game client that came to the main for a game on another server learns where to go
    if (game)
    {
        if (auto misdirected = ansekai::network::homes::misdirected(request))
        {
            return misdirected;
        }
    }

    if (current->setup_done && current->is_public)
    {
        return std::nullopt;
    }

    // The frontend asks about every visitor here, the answer itself tells a stranger nothing
    if (is_local(request) || request.path == "/api/site")
    {
        return std::nullopt;
    }

    // The same answer as a route that doesn't exist, nothing tells that there is a server behind it
    if (!current->setup_done || !(game || network || choices))
    {
        return error_response(404, "not_found");
    }

    return std::nullopt;
}

/**
 * Add the routes of /api/site, /api/setup and /api/admin
 */
void ansekai::site::add_routes(Router &router, const Config &config)
{
    site_limit = config.site_limit;
    auth_limit = config.auth_limit;
    public_origin = origin_of(config.public_url);

    router.add("GET", "/api/site", [&config](const Request &request) { return site_info(config, request); });
    router.add("GET", "/api/site/regions", [](const Request &request) { return regions(request); }, RouteMode::Blocking);
    router.add("POST", "/api/setup", [&config](const Request &request) { return setup(config, request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/state", [](const Request &request) { return admin_state(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/settings", [](const Request &request) { return admin_settings(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/legal", [](const Request &request) { return admin_legal(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/content", [](const Request &request) { return admin_content(request); }, RouteMode::Blocking);
    critical::add_routes(router);
    hero::add_routes(router);
}
