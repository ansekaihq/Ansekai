#include "ansekai/network/homes.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plan_store.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/cache/cache.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/game_mail/accounts.hpp"
#include "ansekai/game_mail/ready.hpp"
#include "ansekai/game_mail/routes.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/http/collect.hpp"
#include "ansekai/jams/jams.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/office/round.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/players/stopped.hpp"
#include "ansekai/site/site.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <cctype>
#include <charconv>
#include <condition_variable>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::network::homes::Answer;
using ansekai::network::homes::Placement;
using ansekai::network::homes::Ticket;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::string_view kTicketHeader = "X-Ansekai-Ticket";
constexpr std::string_view kFileRoute = "/api/storage/file"; // The only route that takes a ticket in its address
constexpr std::string_view kTicketPrefix = "t2";        // A ticket of the panel, the developer holds it
constexpr const char *kProgram = "p";                   // One for a deploy key or the token of a program says so behind its time
constexpr int kProgramFormat = 3;                           // Members of this format know that
constexpr std::string_view kMemberTicketPrefix = "t3";  // A ticket of the main for one call on a member, with its purpose
constexpr std::string_view kMainTicket = "-";        // In place of a user or a game, the main itself asks
constexpr std::size_t kNodeHashSize = 16;             // A ticket names its member by the start of a hash, a name can be long
constexpr std::chrono::seconds kForwardTicket(60);
constexpr std::chrono::minutes kPanelTicket(5);       // The file browser asks for a new one before this ends
constexpr std::chrono::milliseconds kConnectTimeout(3000);
constexpr std::chrono::milliseconds kTimeout(15000);  // For a call on every way it takes together
constexpr std::chrono::milliseconds kLeast(100);      // With less time than this a second way isn't tried
constexpr int kMaxInFlight = 16;                      // Calls to one member at once, a slow member can't take every worker of the main
constexpr int kFailuresToOpen = 3;                    // Calls that got no answer in a row before the main stops trying for a while
constexpr std::chrono::seconds kOpenFor(10);
constexpr std::chrono::seconds kJobPeriod(10);
constexpr uint64_t kKeyRounds = 6; // A node asks the main for the key of gossip every minute
constexpr const char *kPendingGiveUp = "2 minutes";   // A home that didn't take a new game for this long loses it
constexpr std::chrono::seconds kPurgeFor(10); // In one round, a big game goes over many of them
constexpr const char *kPurgeAfter = "60 days";        // What a deleted game kept stays this long, its record and bills stay for good

namespace
{
    std::mutex keys_mutex;
    std::map<std::string, std::string, std::less<>> remote_keys; // Key of a game on another member, the name of that member
    std::optional<std::set<std::string, std::less<>>> members;    // Who is in the network, nothing until the database was asked the first time

    // What the main knows about calling one member
    struct Breaker
    {
        int in_flight = 0;
        int failures = 0;
        Clock::time_point opened = {};
        Clock::time_point open_until = {};
        int64_t calls = 0;          // Since this process started, the observation page shows them
        int64_t failed = 0;         // Calls that got no answer, or were refused here because the member was left alone or busy
        int64_t milliseconds = 0;   // Of the calls that got an answer
        int64_t last_failure = 0;   // Milliseconds since 1970
    };

    int64_t wall_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::mutex breakers_mutex;
    std::map<std::string, Breaker> breakers;
    std::map<std::string, Clock::time_point> last_answer; // When a member answered such a call last
    std::map<std::string, Breaker> asking; // For the calls that ask may_ask, a slow room must not close the panel of a game and the other way around

    // A call got no answer: a few in a row and the member is left alone for a while, after that a single one is enough.
    // One that started before the member was left alone says nothing new, it only waited longer
    void count_failure(Breaker &breaker, Clock::time_point started)
    {
        breaker.failed++;
        breaker.last_failure = wall_ms();

        if (started >= breaker.opened && ++breaker.failures >= kFailuresToOpen)
        {
            breaker.failures = kFailuresToOpen - 1;
            breaker.opened = Clock::now();
            breaker.open_until = breaker.opened + kOpenFor;
        }
    }

    // Is this server no member of the network, the admin took it out: as far as this process knows, it doesn't block
    bool seems_out(const std::string &home)
    {
        std::string own = ansekai::site::settings()->node_name;
        std::scoped_lock lock(keys_mutex);

        return members && home != own && !members->contains(home);
    }

    // The same, and the database has the last word before a member is turned away: one that joined a moment ago may not be in the list yet
    bool out(const std::string &home)
    {
        if (!seems_out(home))
        {
            return false;
        }

        if (ansekai::db::thread_connection().query("SELECT 1 FROM network_members WHERE name = $1", {home}).empty())
        {
            return true;
        }

        std::scoped_lock lock(keys_mutex);

        members->insert(home);

        return false;
    }

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::string node_hash(const std::string &name)
    {
        return ansekai::auth::sha256_hex(name).substr(0, kNodeHashSize);
    }

    // A main that came back out of a copy signs with the key of its paper, for every member that knows the paper: whoever has an older copy of the main has the
    // key of the tickets, and no order of his counts there
    std::string signing_key(const std::string &home, const ansekai::site::Settings &settings)
    {
        std::string key = ansekai::office::papers::signing_key(home);

        return key.empty() ? settings.ticket_private : key;
    }

    std::string order_key(const ansekai::site::Settings &settings)
    {
        std::string key = ansekai::office::papers::order_key();

        return key.empty() ? settings.ticket_public : key;
    }

    std::vector<std::string_view> split(std::string_view text, char separator)
    {
        std::vector<std::string_view> parts;

        for (std::size_t start = 0;;)
        {
            std::size_t end = text.find(separator, start);

            parts.push_back(text.substr(start, end == std::string_view::npos ? end : end - start));

            if (end == std::string_view::npos)
            {
                return parts;
            }

            start = end + 1;
        }
    }

    // One handle for each worker, it keeps its connections open so a call to a member doesn't pay for TLS every time
    CURL *handle()
    {
        thread_local std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);

        curl_easy_reset(curl.get());

        return curl.get();
    }

    Answer call(std::string_view method, const std::string &url, std::string_view body, std::string_view content_type, const std::string &ticket,
                std::chrono::milliseconds timeout)
    {
        CURL *curl = handle();
        curl_slist *list = curl_slist_append(nullptr, ("X-Ansekai-Ticket: " + ticket).c_str());
        std::string format = std::string(ansekai::network::protocol::kHeader) + ": " + std::to_string(ansekai::network::protocol::sending());

        list = curl_slist_append(list, format.c_str());

        if (!content_type.empty())
        {
            list = curl_slist_append(list, ("Content-Type: " + std::string(content_type)).c_str());
        }

        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);
        std::string method_text(method);
        ansekai::http::Collected collected;
        Answer answer;

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method_text.c_str());
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(std::min(kConnectTimeout, timeout).count()));
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout.count()));
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, ansekai::http::collect);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &collected);

        // Its answer names a length that never comes, waiting for the bytes would take the whole time
        if (method == "HEAD")
        {
            curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
        }
        else if (method != "GET")
        {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        }

        if (curl_easy_perform(curl) != CURLE_OK)
        {
            return {};
        }

        char *type = nullptr;

        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &answer.status);
        curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &type);
        answer.content_type = type != nullptr ? type : "application/json";
        answer.body = std::move(collected.body);

        return answer;
    }

    Response node_down(const std::string &home)
    {
        return {.status = 503, .body = json{{"error", "node_down"}, {"node", home}}.dump()};
    }

    // A call that may arrive twice without doing anything twice: reading, and the routes between members, whose jobs send them again anyway.
    // A change the owner of a game makes in the panel isn't one
    bool repeatable(std::string_view method, std::string_view path)
    {
        return method == "GET" || method == "HEAD" || path.starts_with("/api/network/");
    }

    // What a node answered as the browser of the owner gets it. The node only gives the status and the bytes, it could be in wrong hands:
    // a page or a script under the address of the main would run with the session of the owner, on every server
    Response passed_on(Answer answer)
    {
        std::string_view type = std::string_view(answer.content_type).substr(0, answer.content_type.find(';'));
        bool file = type == "application/octet-stream";
        bool picture = type == "image/png"; // A browser that is told so and sniffs nothing shows it or shows nothing

        if (answer.status < 200 || answer.status > 599 || (answer.status >= 300 && answer.status < 400) || (!file && !picture && type != "application/json"))
        {
            return error_response(502, "node_failed");
        }

        Response response{.status = static_cast<int>(answer.status), .content_type = file ? "application/octet-stream" : picture ? "image/png" : "application/json", .body = std::move(answer.body)};

        response.headers.emplace_back("X-Content-Type-Options", "nosniff");
        response.headers.emplace_back("Content-Security-Policy", "default-src 'none'; sandbox");

        if (file)
        {
            response.headers.emplace_back("Content-Disposition", "attachment");
        }

        // Its address names it for good, another picture has another one
        if (picture && answer.status == 200)
        {
            response.headers.emplace_back("Cache-Control", "private, max-age=86400, immutable");
        }

        return response;
    }

    // The account as a node keeps it, without its password, nobody signs in on a node
    json user_json(Database &database, const std::string &user_id)
    {
        auto locked_games = [](Database &database, const std::string &owner) {
            json ids = json::array();

            for (const auto &game : database.query("SELECT id FROM games WHERE owner_id = $1 AND locked_at IS NOT NULL AND deleted_at IS NULL", {owner}))
            {
                ids.push_back(*game[0]);
            }

            return ids;
        };
        auto rows = database.query("SELECT id, email, display_name, username, plan, status, "
                                   "to_char(status_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), status_reason, spend_rules::text, "
                                   "COALESCE(mail_day_limit, 0), COALESCE(mail_day_plan, ''), COALESCE(mail_stopped, '') FROM users WHERE id = $1",
                                   {user_id});

        if (rows.empty())
        {
            return nullptr;
        }

        const auto &row = rows.front();
        auto text = [](const ansekai::db::Value &value) { return value ? json(*value) : json(nullptr); };
        json jam_games = json::object();

        for (const auto &game : database.query("SELECT id, extra_limits::text FROM games WHERE owner_id = $1 AND extra_limits <> '{}' AND deleted_at IS NULL", {user_id}))
        {
            jam_games[*game[0]] = json::parse(*game[1]);
        }

        // Everybody has the unlimited plan while the site says so, only the main knows that. A node of an older build knows three plans and gets the largest for every
        // other one: too much for the days of an update harms nobody, and with too little it would stop loops and drop saves that nothing brings back.
        // A plan nobody knows here goes as it is: a node doesn't know it either, refuses the account and keeps what it had
        auto known = ansekai::auth::find_plan(*row[4]);
        std::string plan = known ? known->id : *row[4];

        // The hold goes along, a node stops the games of a held account by itself; so do the overage limits, a node holds back its games by itself
        json user = {{"id", *row[0]},         {"email", text(row[1])},       {"displayName", *row[2]}, {"username", text(row[3])},
                     {"plan", ansekai::auth::part_of_the_build(plan) ? plan : "live"}, {"planId", plan}, {"status", *row[5]},           {"statusUntil", text(row[6])}, {"statusReason", *row[7]},
                     {"spendRules", json::parse(*row[8])}, {"jamGames", jam_games}, {"lockedGames", locked_games(database, user_id)},
                     {"mail", {{"limit", std::stoi(*row[9])}, {"plan", *row[10]}, {"stopped", *row[11]}}}};

        if (auto limits = ansekai::auth::plan_store::definition(plan))
        {
            user["planLimits"] = *limits;
        }

        // A number of mails counts while the plan isn't smaller than the one it was approved on, so the node needs that one too
        if (auto limits = ansekai::auth::plan_store::definition(*row[10]))
        {
            user["mail"]["planLimits"] = *limits;
        }

        return user;
    }

    // The plan of an account as the main says it, a main of an older build only knows the three of the build
    std::string plan_of(const json &user)
    {
        std::string plan = text_field(user, "planId");

        return plan.empty() ? text_field(user, "plan") : plan;
    }

    // The plans of an account come before the account: with a plan nobody knows here its loops would stop and its cache would go. False when one is missing, then nothing
    // of the account is stored and the main sends it again. It is no part of a transaction, memory shows a plan only once the database keeps it
    bool learn_plans(Database &database, const json &user)
    {
        if (user.contains("mail") && user["mail"].is_object() && user["mail"].contains("planLimits"))
        {
            static_cast<void>(ansekai::auth::plan_store::learn(database, user["mail"]["planLimits"]));
        }

        if (user.contains("planLimits") && !ansekai::auth::plan_store::learn(database, user["planLimits"]))
        {
            return false;
        }

        return ansekai::auth::find_plan(plan_of(user)).has_value();
    }

    void store_user(Database &database, const json &user)
    {
        auto text = [&user](const char *name) { return user.contains(name) && user[name].is_string() ? ansekai::db::Value(user[name].get<std::string>()) : std::nullopt; };

        std::string status = user.contains("status") && user["status"].is_string() ? user["status"].get<std::string>() : "active";

        std::string rules = user.contains("spendRules") && user["spendRules"].is_object() ? user["spendRules"].dump() : "{}";

        database.query("INSERT INTO users (id, email, display_name, username, plan, status, status_until, status_reason, spend_rules) "
                       "VALUES ($1, $2, $3, $4, $5, $6, $7::timestamptz, COALESCE($8, ''), $9::jsonb) "
                       "ON CONFLICT (id) DO UPDATE SET email = $2, display_name = $3, username = $4, plan = $5, status = $6, status_until = $7::timestamptz, "
                       "status_reason = COALESCE($8, ''), spend_rules = $9::jsonb",
                       {text("id"), text("email"), text("displayName"), text("username"), plan_of(user),
                        status == "suspended" || status == "banned" ? status : "active", text("statusUntil"), text("statusReason"), rules});
    }

    // How many mails a day the admin approved for its addresses of ours, and what stops them. A main that says nothing about mails changes nothing
    void store_mail(Database &database, const std::string &user_id, const json &user)
    {
        if (!user.contains("mail") || !user["mail"].is_object())
        {
            return;
        }

        const json &mail = user["mail"];
        std::string stopped = text_field(mail, "stopped");
        int limit = mail.contains("limit") && mail["limit"].is_number_integer() ? static_cast<int>(std::clamp<int64_t>(mail["limit"].get<int64_t>(), 0, 1000000000)) : 0;

        database.query("UPDATE users SET mail_day_limit = NULLIF($2::int, 0), mail_day_plan = NULLIF($3, ''), mail_stopped = NULLIF($4, '') WHERE id = $1",
                       {user_id, std::to_string(limit), text_field(mail, "plan"), stopped == "texts" || stopped == "all" ? stopped : ""});

        ansekai::game_mail::try_again(database, user_id);
    }

    // What the jams of its games add to the plan, a game that isn't named has nothing more. A main that says nothing about jams changes nothing
    void store_jam_games(Database &database, const std::string &user_id, const json &user)
    {
        if (user.contains("jamGames") && user["jamGames"].is_object())
        {
            database.query("UPDATE games SET extra_limits = COALESCE($2::jsonb -> id::text, '{}') WHERE owner_id = $1 AND extra_limits IS DISTINCT FROM COALESCE($2::jsonb -> id::text, '{}')",
                           {user_id, user["jamGames"].dump()});
        }
    }

    // An older node answers without saying that it took the limits of the jams, of the mails or of a plan that isn't one of its own. Its account counts as not
    // delivered, so it hears them once it is updated
    bool took_everything(const json &user, const Answer &answer)
    {
        auto games = user.find("jamGames");
        json said = ansekai::core::parse_json(answer.body);

        auto took = [&said](const char *what) { return said.is_object() && said.value(what, json(false)) == json(true); };
        auto mail = user.find("mail");
        bool plain = mail == user.end() || (mail->value("limit", 0) == 0 && mail->value("stopped", std::string()).empty());
        bool own_plan = ansekai::auth::part_of_the_build(text_field(user, "planId"));

        return (games == user.end() || games->empty() || took("jamGames")) && (plain || took("mail")) && (own_plan || took("plans"));
    }

    // The main calls these on a node, each with a ticket for exactly what it does
    Response node_create(const Request &request)
    {
        auto settings = ansekai::site::settings();
        auto ticket = ansekai::network::homes::read_member_ticket(request, "create");
        json body = ansekai::core::parse_json(request.body);

        if (settings->role != "node" || !ticket)
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || !body.contains("game") || !body["game"].is_object() || !body.contains("owner") || !body["owner"].is_object() ||
            text_field(body["owner"], "id") != ticket->user || text_field(body["game"], "id") != ticket->game)
        {
            return error_response(400, "invalid_request");
        }

        const json &game = body["game"];
        auto &database = ansekai::db::thread_connection();

        if (!learn_plans(database, body["owner"]))
        {
            return error_response(409, "unknown_plan");
        }

        ansekai::db::Transaction transaction(database);

        store_user(database, body["owner"]);

        // A retry after a lost answer finds the game already here
        database.query("INSERT INTO games (id, owner_id, name, created_at, api_key, home, region) VALUES ($1, $2, $3, $4::timestamptz, $5, $6, $7) "
                       "ON CONFLICT (id) DO NOTHING",
                       {ticket->game, ticket->user, text_field(game, "name"), text_field(game, "createdAt"),
                        text_field(game, "apiKey"), settings->node_name, text_field(game, "region")});
        store_jam_games(database, ticket->user, body["owner"]);
        store_mail(database, ticket->user, body["owner"]);
        transaction.commit();

        return {.status = 201, .body = json{{"jamGames", true}, {"mail", true}, {"plans", true}}.dump()};
    }

    // A game the main gave up on, nobody ever saw it ready
    Response node_drop(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_member_ticket(request, "drop");

        if (ansekai::site::settings()->role != "node" || !ticket || !is_uuid(ticket->game))
        {
            return error_response(404, "not_found");
        }

        ansekai::db::thread_connection().query("DELETE FROM games WHERE id = $1 AND owner_id = $2", {ticket->game, ticket->user});

        return {.body = "{}"};
    }

    // The main deleted a game of this node, its clients and loops stop now, what it kept goes after a while
    Response node_stop(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_member_ticket(request, "stop");

        if (ansekai::site::settings()->role != "node" || !ticket || !is_uuid(ticket->game))
        {
            return error_response(404, "not_found");
        }

        ansekai::db::thread_connection().query("UPDATE games SET deleted_at = COALESCE(deleted_at, now()) WHERE id = $1 AND owner_id = $2", {ticket->game, ticket->user});
        ansekai::loops::stop_game(ticket->game);
        ansekai::players::stop_clients(ticket->game);
        ansekai::cache::drop_game(ticket->game);
        ansekai::game_mail::forget_logins(ansekai::db::thread_connection(), ticket->game);

        return {.body = "{}"};
    }

    // Games deleted long enough ago lose what they kept, on every server for its own games
    void purge_deleted(Database &database)
    {
        auto until = std::chrono::steady_clock::now() + kPurgeFor;

        for (const auto &row : database.query("SELECT id FROM games WHERE purged_at IS NULL AND deleted_at < now() - $1::interval ORDER BY deleted_at", {kPurgeAfter}))
        {
            // A game that can't go leaves the ones after it their turn
            try
            {
                ansekai::loops::stop_game(*row[0]);

                if (!ansekai::games::purge_game(database, *row[0], until))
                {
                    return;
                }
            }
            catch (const ansekai::db::DatabaseError &error)
            {
                if (error.unavailable())
                {
                    throw;
                }

                std::cerr << "what the deleted game " << *row[0] << " kept stays for now: " << error.what() << std::endl;
            }
        }
    }

    Response node_user(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_member_ticket(request, "user");
        json body = ansekai::core::parse_json(request.body);

        if (ansekai::site::settings()->role != "node" || !ticket || ticket->game != kMainTicket)
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || text_field(body, "id") != ticket->user)
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();

        if (!learn_plans(database, body))
        {
            return error_response(409, "unknown_plan");
        }

        store_user(database, body);
        store_jam_games(database, ticket->user, body);
        store_mail(database, ticket->user, body);
        ansekai::loops::apply_plan(ticket->user);

        // The games of the account that the main locked for the game limit of its plan, or let go
        if (body.contains("lockedGames") && body["lockedGames"].is_array())
        {
            std::string locked;

            for (const auto &id : body["lockedGames"])
            {
                locked += (locked.empty() ? "" : ",") + (id.is_string() ? id.get<std::string>() : "");
            }

            database.query("UPDATE games SET locked_at = CASE WHEN id::text = ANY(string_to_array($2, ',')) THEN COALESCE(locked_at, now()) END "
                           "WHERE owner_id = $1 AND deleted_at IS NULL",
                           {ticket->user, locked});

            for (const auto &row : database.query("SELECT id FROM games WHERE owner_id = $1 AND locked_at IS NOT NULL AND deleted_at IS NULL", {ticket->user}))
            {
                ansekai::loops::stop_game(*row[0]);
            }
        }

        // A held account: new clients are refused by the access check, connected ones are cut and its loops stop here
        if (!database.query("SELECT 1 FROM users u WHERE u.id = $1 AND u.status <> 'active' AND (u.status_until IS NULL OR u.status_until > now())", {ticket->user}).empty())
        {
            ansekai::loops::stop_games_of(ticket->user);
        }

        ansekai::players::follow_hold(database, ticket->user);

        return {.body = json{{"jamGames", true}, {"mail", true}, {"plans", true}}.dump()};
    }

    // Every region with its servers that take new games, the panel offers them when a game is created
    Response regions(const Request &request)
    {
        if (!ansekai::auth::request_user(request))
        {
            return error_response(401, "not_signed_in");
        }

        auto settings = ansekai::site::settings();
        auto health = ansekai::network::gossip::health();
        std::map<std::string, std::pair<int, int>> counts; // Servers, healthy ones
        std::map<std::string, std::string> probes;         // A healthy server of the region, the browser times a ping to it

        for (const auto &row : ansekai::db::thread_connection().query("SELECT name, region FROM network_members WHERE region <> '' AND takes_games ORDER BY joined_at"))
        {
            auto found = health.find(*row[0]);
            bool self = *row[0] == settings->node_name;
            bool healthy = self || (found != health.end() && found->second.status == "alive");

            counts[*row[1]].first++;
            counts[*row[1]].second += healthy ? 1 : 0;

            // This server answers under the address of the site, the others under their own
            if (healthy && (self || !probes.contains(*row[1])))
            {
                probes[*row[1]] = self ? "" : ansekai::network::url_of(*row[0]);
            }
        }

        json list = json::array();

        for (const auto &[name, count] : counts)
        {
            auto probe = probes.find(name);

            list.push_back({{"name", name}, {"servers", count.first}, {"healthy", count.second}, {"probe", probe != probes.end() ? json(probe->second) : json(nullptr)}});
        }

        // A server that isn't in a network yet keeps every game
        return {.body = json{{"regions", list}, {"default", ansekai::network::homes::default_region(ansekai::db::thread_connection())}, {"open", !list.empty() || settings->network_id.empty()}}.dump()};
    }

    // The file browser of the panel moves files with the home itself, the main can't carry a stream
    Response panel_ticket(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        std::string game = body.is_object() ? text_field(body, "gameId") : "";
        auto rows = is_uuid(game) ? ansekai::db::thread_connection().query("SELECT home, state FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {game, user->id})
                                  : ansekai::db::Rows{};

        if (rows.empty())
        {
            return error_response(404, "game_not_found");
        }

        const std::string &home = *rows.front()[0];

        if (home.empty() || home == ansekai::site::settings()->node_name)
        {
            return {.body = json{{"url", ""}, {"ticket", ""}}.dump()};
        }

        if (*rows.front()[1] == "pending" || ansekai::network::homes::down(home))
        {
            return node_down(home);
        }

        return {.body = json{{"url", ansekai::network::url_of(home)}, {"ticket", ansekai::network::homes::ticket(user->id, game, home, kPanelTicket, false)}}.dump()}; // It stands in addresses of pictures, whoever has one isn't the owner in person
    }

    // Any member answers where a game lives, the SDK asks here once and remembers it
    Response home_of(const Request &request)
    {
        std::string key(request.header("X-Ansekai-Key"));

        if (key.empty())
        {
            key = request.query_value("key");
        }

        bool looks_like_one = !key.empty() && std::ranges::none_of(key, [](char sign) { return static_cast<unsigned char>(sign) > 126; });
        auto rows = !looks_like_one ? ansekai::db::Rows{} : ansekai::db::thread_connection().query("SELECT home, region FROM games WHERE api_key = $1", {key});

        if (rows.empty())
        {
            return error_response(404, "game_not_found");
        }

        auto settings = ansekai::site::settings();
        const std::string &home = *rows.front()[0];

        // The players of a game sign in on its home, nobody is sent to a server that is out of the network
        if (out(home))
        {
            return node_down(home);
        }

        // Empty tells the SDK to stay where it asked, the main serves its own games under the address of the site
        std::string url = home.empty() || (home == settings->node_name && settings->role == "main") ? "" : ansekai::network::url_of(home);

        return {.body = json{{"home", url}, {"region", *rows.front()[1]}}.dump()};
    }

    void forget_key(const std::string &key)
    {
        std::scoped_lock lock(keys_mutex);

        remote_keys.erase(key);
    }

    // Games whose home didn't take them yet, each one is tried again and dropped when it waited too long
    void sweep_pending(Database &database)
    {
        auto rows = database.query("SELECT id, home, api_key, owner_id, created_at < now() - $1::interval FROM games WHERE state = 'pending'", {kPendingGiveUp});

        for (const auto &row : rows)
        {
            if (!ansekai::network::homes::open_remote(database, *row[1], *row[0]))
            {
                continue;
            }

            if (*row[4] == "t" && !database.query("DELETE FROM games WHERE id = $1 AND state = 'pending' RETURNING id", {*row[0]}).empty())
            {
                forget_key(*row[2]);

                // The home may have written it after all, then it goes there too
                (void)ansekai::network::homes::call_member(*row[1], "POST", "/api/network/games/drop", "", "", ansekai::network::homes::member_ticket("drop", *row[3], *row[0], *row[1], kForwardTicket));
                std::cerr << "game " << *row[0] << " was dropped, " << *row[1] << " never took it" << std::endl;
            }
        }
    }
} // namespace

/**
 * Call a member from the main
 */
std::expected<Answer, Response> ansekai::network::homes::call_member(const std::string &home, std::string_view method, std::string_view path, std::string_view body,
                                                                 std::string_view content_type, const std::string &ticket)
{
    // What this server signs and sends is about accounts and their games, a server the admin took out hears none of it
    if (out(home))
    {
        return std::unexpected(node_down(home));
    }

    {
        std::scoped_lock lock(breakers_mutex);
        Breaker &breaker = breakers[home];

        breaker.calls++;

        if (Clock::now() < breaker.open_until || breaker.in_flight >= kMaxInFlight)
        {
            breaker.failed++;
            breaker.last_failure = wall_ms();
        }

        if (Clock::now() < breaker.open_until)
        {
            return std::unexpected(node_down(home));
        }

        if (breaker.in_flight >= kMaxInFlight)
        {
            return std::unexpected(Response{.status = 503, .body = json{{"error", "node_busy"}, {"node", home}}.dump()});
        }

        breaker.in_flight++;
    }

    // Counted down however the call ends, one that threw would keep its place among the calls of the member until the next start
    struct InFlight
    {
        const std::string &member;

        ~InFlight()
        {
            std::scoped_lock lock(breakers_mutex);

            breakers[member].in_flight--;
        }
    } in_flight{home};

    auto started = Clock::now();
    std::string format = std::to_string(ansekai::network::protocol::sending());
    Answer answer;

    // The transport of the network first, HTTP when it can't take the call
    auto peer = ansekai::network::peers::call(home, method, path, {{"X-Ansekai-Ticket", ticket}, {std::string(ansekai::network::protocol::kHeader), format}}, body, content_type, kTimeout);
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(kTimeout - (Clock::now() - started));

    if (peer)
    {
        answer = {peer->status, peer->content_type, std::move(peer->body)};
    }
    else if (left >= kLeast && (peer.error() == ansekai::network::peers::Missed::Unsent || repeatable(method, path)))
    {
        answer = call(method, ansekai::network::url_of(home) + std::string(path), body, content_type, ticket, left);
    }

    std::scoped_lock lock(breakers_mutex);
    Breaker &breaker = breakers[home];

    if (answer.status != 0)
    {
        breaker.failures = 0;
        breaker.milliseconds += std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
        return answer;
    }

    count_failure(breaker, started);

    return std::unexpected(node_down(home));
}

/**
 * May a member be asked now
 */
bool ansekai::network::homes::may_ask(const std::string &member)
{
    std::scoped_lock lock(breakers_mutex);
    auto found = asking.find(member);

    return found == asking.end() || Clock::now() >= found->second.open_until;
}

/**
 * How a call to a member went
 */
void ansekai::network::homes::asked(const std::string &member, bool answered)
{
    std::scoped_lock lock(breakers_mutex);

    if (answered)
    {
        asking.erase(member);
        last_answer[member] = Clock::now();
    }
    else
    {
        count_failure(asking[member], Clock::now());
    }
}

/**
 * Did a member answer since a moment
 */
bool ansekai::network::homes::answered_since(const std::string &member, std::chrono::steady_clock::time_point moment)
{
    std::scoped_lock lock(breakers_mutex);
    auto found = last_answer.find(member);

    return found != last_answer.end() && found->second >= moment;
}

/**
 * Sign a ticket for a member
 */
std::string ansekai::network::homes::ticket(const std::string &user_id, const std::string &game_id, const std::string &home, std::chrono::seconds life, bool person)
{
    auto settings = ansekai::site::settings();

    if (settings->ticket_private.empty())
    {
        throw std::runtime_error("only the main signs tickets");
    }

    std::string text = std::string(kTicketPrefix) + "." + user_id + "." + game_id + "." + node_hash(home) + "." + std::to_string(now_seconds() + life.count());

    // The node can't see what the main was asked with: a program gets less than its owner. A node from before this knows no such ticket, it gets the one
    // it does until it is updated
    auto health = person ? std::map<std::string, ansekai::network::gossip::Health>{} : ansekai::network::gossip::health();
    auto known = health.find(home);
    bool before = known != health.end() && known->second.newest != 0 && known->second.newest < kProgramFormat;

    text += person || before ? "" : std::string(".") + kProgram;

    return text + "." + ansekai::auth::sign(signing_key(home, *settings), text);
}

/**
 * Sign a ticket for one call of the main on a member
 */
std::string ansekai::network::homes::member_ticket(std::string_view purpose, const std::string &user_id, const std::string &game_id, const std::string &home,
                                                   std::chrono::seconds life)
{
    auto settings = ansekai::site::settings();

    if (settings->ticket_private.empty())
    {
        throw std::runtime_error("only the main signs tickets");
    }

    std::string text = std::string(kMemberTicketPrefix) + "." + std::string(purpose) + "." + user_id + "." + game_id + "." + node_hash(home) + "." +
                       std::to_string(now_seconds() + life.count());

    return text + "." + ansekai::auth::sign(signing_key(home, *settings), text);
}

/**
 * The ticket of a call of the main for this purpose
 */
std::optional<Ticket> ansekai::network::homes::read_member_ticket(const Request &request, std::string_view purpose)
{
    auto settings = ansekai::site::settings();
    std::string ticket(request.header(kTicketHeader));
    auto parts = split(ticket, '.');

    if (parts.size() != 7 || parts[0] != kMemberTicketPrefix || parts[1] != purpose || settings->ticket_public.empty())
    {
        return std::nullopt;
    }

    auto who = [](std::string_view text) { return text == kMainTicket || is_uuid(text); };
    int64_t until = 0;
    std::string_view signed_part = std::string_view(ticket).substr(0, ticket.rfind('.'));

    if (!who(parts[2]) || !who(parts[3]) || parts[4] != node_hash(settings->node_name) ||
        std::from_chars(parts[5].data(), parts[5].data() + parts[5].size(), until).ec != std::errc{} || until < now_seconds() ||
        !ansekai::auth::verify_signature(order_key(*settings), signed_part, parts[6]))
    {
        return std::nullopt;
    }

    return Ticket{std::string(parts[2]), std::string(parts[3])};
}

/**
 * The ticket of a request
 */
std::optional<Ticket> ansekai::network::homes::read_ticket(const Request &request)
{
    auto settings = ansekai::site::settings();
    std::string ticket(request.header(kTicketHeader));

    // A picture or a download of the panel can't send a header, only the bytes of a file read a ticket in the address: it may end up in a log, a history
    // or a link someone shares, and the other routes of the game would show its players to whoever has it for five minutes
    if (ticket.empty() && (request.method == "GET" || request.method == "HEAD") && request.path == kFileRoute)
    {
        ticket = request.query_value("ticket");
    }

    auto parts = split(ticket, '.');

    bool person = parts.size() == 6;

    if ((!person && (parts.size() != 7 || parts[5] != kProgram)) || parts[0] != kTicketPrefix || settings->ticket_public.empty())
    {
        return std::nullopt;
    }

    auto who = [](std::string_view text) { return text == kMainTicket || is_uuid(text); };
    int64_t until = 0;
    std::string_view signed_part = std::string_view(ticket).substr(0, ticket.rfind('.'));

    if (!who(parts[1]) || !who(parts[2]) || parts[3] != node_hash(settings->node_name) ||
        std::from_chars(parts[4].data(), parts[4].data() + parts[4].size(), until).ec != std::errc{} || until < now_seconds() ||
        !ansekai::auth::verify_signature(order_key(*settings), signed_part, parts.back()))
    {
        return std::nullopt;
    }

    return Ticket{std::string(parts[1]), std::string(parts[2]), person};
}

/**
 * The game a request of the panel is about
 */
std::string ansekai::network::homes::request_game(const Request &request)
{
    if (games_differ(request))
    {
        return "";
    }

    for (const char *name : {"id", "gameId"})
    {
        if (std::string game = request.query_value(name); !game.empty())
        {
            return game;
        }
    }

    json body = ansekai::core::parse_json(request.body);

    return body.is_object() ? text_field(body, "gameId") : "";
}

/**
 * Does a request name two different games
 */
bool ansekai::network::homes::games_differ(const Request &request)
{
    std::string seen;
    bool differ = false;

    auto see = [&seen, &differ](const std::string &game)
    {
        if (!game.empty())
        {
            differ = differ || (!seen.empty() && game != seen);
            seen = seen.empty() ? game : seen;
        }
    };

    see(request.query_value("id"));
    see(request.query_value("gameId"));

    if (json body = ansekai::core::parse_json(request.body); body.is_object() && body.contains("gameId"))
    {
        // A gameId that isn't text is no game a check could have seen
        differ = differ || !body["gameId"].is_string();
        see(text_field(body, "gameId"));
    }

    return differ;
}

/**
 * Send a request of the panel to the home of its game
 */
std::optional<Response> ansekai::network::homes::forward(const Request &request)
{
    auto settings = ansekai::site::settings();

    if (settings->role != "main" || (request.path != "/api/game" && !request.path.starts_with("/api/game/")) || request.path == "/api/game/ticket" ||
        request.path == "/api/game/delete")
    {
        return std::nullopt;
    }

    std::string game = request_game(request);
    auto user = is_uuid(game) ? ansekai::auth::request_user(request) : std::nullopt;

    if (!user)
    {
        return std::nullopt;
    }

    auto rows = ansekai::db::thread_connection().query("SELECT home, state FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {game, user->id});

    if (rows.empty() || rows.front()[0]->empty() || *rows.front()[0] == settings->node_name)
    {
        return std::nullopt;
    }

    const std::string &home = *rows.front()[0];

    if (*rows.front()[1] == "pending")
    {
        return Response{.status = 503, .body = json{{"error", "game_pending"}, {"node", home}}.dump()};
    }

    if (down(home))
    {
        return node_down(home);
    }

    // Only the main knows the domain of the addresses of ours, no own account may stand below it
    if (request.path == "/api/game/mail/save" && ansekai::game_mail::below_ours(text_field(ansekai::core::parse_json(request.body), "address")))
    {
        return error_response(400, "address_of_site");
    }

    std::string path = std::string(request.path) + (request.query.empty() ? "" : "?" + std::string(request.query));
    auto answer = call_member(home, request.method, path, request.body, request.header("Content-Type"), ticket(user->id, game, home, kForwardTicket, request.header("Authorization").empty()));

    // No answer may be a yes that got lost
    ansekai::game_mail::tell_owner(request, user->id, game, answer ? static_cast<int>(answer->status) : 0);

    if (!answer)
    {
        return answer.error();
    }

    // Only the main knows the jams of the account, the settings of a game pick one of them
    if (request.path == "/api/game" && answer->status == 200 && request.header("Authorization").empty())
    {
        json body = ansekai::core::parse_json(answer->body);

        if (body.is_object() && body.contains("game") && body["game"].is_object())
        {
            body["game"].update(ansekai::jams::choice_of(ansekai::db::thread_connection(), user->id, user->plan, game));
            answer->body = body.dump(-1, ' ', false, json::error_handler_t::replace);
        }
    }

    return passed_on(std::move(*answer));
}

/**
 * A game client on the wrong server
 */
std::optional<Response> ansekai::network::homes::misdirected(const Request &request)
{
    // A room of a game of another server can run here, its players come with the key of their game
    if (ansekai::site::settings()->role != "main" || request.path.starts_with("/api/network/") || request.path == "/api/rooms/link")
    {
        return std::nullopt;
    }

    std::string key(request.header("X-Ansekai-Key"));

    if (key.empty() && request.path.starts_with("/api/"))
    {
        key = request.query_value("key");
    }

    if (key.empty())
    {
        return std::nullopt;
    }

    std::string home;

    {
        std::scoped_lock lock(keys_mutex);
        auto found = remote_keys.find(key);

        if (found == remote_keys.end())
        {
            return std::nullopt;
        }

        home = found->second;
    }

    // Its players sign in there, nobody is sent to a server that is out of the network
    if (seems_out(home))
    {
        return ansekai::players::client_cors(node_down(home));
    }

    // A link to a file can be made before the SDK knows the home, an image tag follows a redirect
    if (request.method == "GET" && request.path == "/api/storage/file")
    {
        return ansekai::http::redirect_response(ansekai::network::url_of(home) + std::string(request.path) + "?" + std::string(request.query));
    }

    // 421 is the code of a request that reached a server that doesn't serve it
    return ansekai::players::client_cors({.status = 421, .body = json{{"error", "wrong_home"}, {"home", ansekai::network::url_of(home)}}.dump()});
}

/**
 * Remember the keys of games on other members
 */
void ansekai::network::homes::load(Database &database)
{
    load_members(database);

    auto rows = database.query("SELECT api_key, home FROM games WHERE home <> '' AND home <> (SELECT node_name FROM site_settings)");
    std::scoped_lock lock(keys_mutex);

    remote_keys.clear();

    for (const auto &row : rows)
    {
        remote_keys.emplace(*row[0], *row[1]);
    }
}

/**
 * Remember who is in the network
 */
void ansekai::network::homes::load_members(Database &database)
{
    // One at a time: the answer of an older question mustn't replace a newer one, a member that just went out would be back
    static std::mutex loading;
    std::scoped_lock one(loading);
    std::set<std::string, std::less<>> names;

    for (const auto &row : database.query("SELECT name FROM network_members"))
    {
        names.insert(*row[0]);
    }

    std::scoped_lock lock(keys_mutex);

    members = std::move(names);
}

/**
 * Is it a member of the network
 */
bool ansekai::network::homes::in_network(const std::string &member)
{
    std::scoped_lock lock(keys_mutex);

    return members && members->contains(member);
}

/**
 * Pick the member of a region for a new game
 */
std::expected<Placement, Response> ansekai::network::homes::place(Database &database, const std::string &region)
{
    auto settings = ansekai::site::settings();

    // A server that isn't in a network yet keeps every game, they get its region when it makes one
    if (settings->network_id.empty())
    {
        return Placement{settings->node_name, settings->region};
    }

    std::string open = default_region(database);
    std::string wanted = region.empty() ? open : ansekai::network::clean_region(region);

    if (wanted.empty() && !region.empty())
    {
        return std::unexpected(error_response(400, "invalid_region"));
    }

    if (open.empty())
    {
        return std::unexpected(error_response(409, "new_games_closed"));
    }

    auto rows = database.query("SELECT m.name, (SELECT count(*) FROM games g WHERE g.home = m.name) AS games FROM network_members m "
                               "WHERE m.region = $1 AND m.takes_games ORDER BY games, m.joined_at, m.name",
                               {wanted});

    if (rows.empty())
    {
        if (database.query("SELECT 1 FROM network_members WHERE region = $1 LIMIT 1", {wanted}).empty())
        {
            return std::unexpected(error_response(400, "unknown_region"));
        }

        // A program that asks for a region doesn't always know the list, so the ones that take new games come with the answer
        json regions = json::array();

        for (const auto &row : database.query("SELECT DISTINCT region FROM network_members WHERE takes_games AND region <> '' ORDER BY region"))
        {
            regions.push_back(*row[0]);
        }

        return std::unexpected(Response{.status = 409, .body = json{{"error", "region_closed"}, {"regions", regions}}.dump()});
    }

    // A member gossip saw alive, or this server; one that missed pings lately, or that nobody heard from since it joined, only when no other is there
    // A member gossip doesn't know at all may be a name nobody answers to anymore, a game sent there would never open
    auto health = ansekai::network::gossip::health();
    std::optional<std::string> doubtful;

    for (const auto &row : rows)
    {
        auto found = health.find(*row[0]);
        std::string status = found != health.end() ? found->second.status : "";
        bool heard = found != health.end() && found->second.last_seen > 0;

        if (*row[0] == settings->node_name || (status == "alive" && heard))
        {
            return Placement{*row[0], wanted};
        }

        if ((status == "suspect" || status == "alive") && !doubtful)
        {
            doubtful = *row[0];
        }
    }

    if (doubtful)
    {
        return Placement{*doubtful, wanted};
    }

    return std::unexpected(error_response(503, "region_down"));
}

/**
 * Does a member still take new games
 */
bool ansekai::network::homes::hold(Database &database, const Placement &placement)
{
    return ansekai::site::settings()->network_id.empty() ||
           !database.query("SELECT 1 FROM network_members WHERE name = $1 AND region = $2 AND takes_games FOR SHARE", {placement.name, placement.region}).empty();
}

/**
 * The region of a game that names none
 */
std::string ansekai::network::homes::default_region(Database &database)
{
    auto settings = ansekai::site::settings();

    if (settings->network_id.empty())
    {
        return settings->region;
    }

    auto rows = database.query("SELECT region FROM network_members WHERE takes_games AND region <> '' ORDER BY (region = $1) DESC, joined_at, name LIMIT 1", {settings->region});

    return rows.empty() ? "" : *rows.front()[0];
}

/**
 * Write a pending game on its home
 */
std::optional<Response> ansekai::network::homes::open_remote(Database &database, const std::string &home, const std::string &game_id)
{
    auto rows = database.query("SELECT id, name, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), api_key, region, owner_id "
                               "FROM games WHERE id = $1",
                               {game_id});

    if (rows.empty())
    {
        return error_response(404, "game_not_found");
    }

    const auto &row = rows.front();

    // A client of the game can't reach the main for it, even while it waits
    {
        std::scoped_lock lock(keys_mutex);
        remote_keys.emplace(*row[3], home);
    }

    // The account goes along with the game, and that server may know something of it this one lost with its last hours
    if (!ansekai::office::round::may_tell(database, *row[5], home))
    {
        return node_down(home);
    }

    json owner = user_json(database, *row[5]);
    json body = {{"game", {{"id", *row[0]}, {"name", *row[1]}, {"createdAt", *row[2]}, {"apiKey", *row[3]}, {"region", *row[4]}}},
                 {"owner", owner}};
    auto answer = call_member(home, "POST", "/api/network/games", body.dump(), "application/json", member_ticket("create", *row[5], game_id, home, kForwardTicket));

    if (!answer || answer->status != 201)
    {
        std::cerr << "opening game " << game_id << " on " << home << " failed, status " << (answer ? answer->status : 0) << std::endl;
        return answer ? node_down(home) : answer.error();
    }

    database.query("UPDATE games SET state = 'ready' WHERE id = $1", {game_id});

    // The home took the account with the game, as it was then
    if (took_everything(owner, *answer))
    {
        database.query("INSERT INTO account_deliveries (user_id, home, revision) SELECT id, $2, account_revision FROM users WHERE id = $1 "
                       "ON CONFLICT (user_id, home) DO UPDATE SET revision = GREATEST(account_deliveries.revision, EXCLUDED.revision)",
                       {*row[5], home});
    }

    return std::nullopt;
}

/**
 * What the calls to every member did
 */
std::map<std::string, ansekai::network::homes::CallStats> ansekai::network::homes::call_stats()
{
    std::map<std::string, CallStats> stats;
    std::scoped_lock lock(breakers_mutex);
    auto now = Clock::now();

    for (const auto &[home, breaker] : breakers)
    {
        int64_t answered = breaker.calls - breaker.failed;

        stats[home] = {breaker.calls,
                       breaker.failed,
                       answered > 0 ? breaker.milliseconds / answered : 0,
                       breaker.in_flight,
                       now < breaker.open_until ? std::chrono::duration_cast<std::chrono::seconds>(breaker.open_until - now).count() + 1 : 0,
                       breaker.last_failure};
    }

    return stats;
}

/**
 * Tell the home of a deleted game to stop it
 */
bool ansekai::network::homes::stop_remote(Database &database, const std::string &home, const std::string &game_id, const std::string &owner_id)
{
    auto answer = call_member(home, "POST", "/api/network/games/stop", "", "", member_ticket("stop", owner_id, game_id, home, kForwardTicket));

    if (!answer || answer->status != 200)
    {
        return false;
    }

    database.query("UPDATE games SET home_stopped = true WHERE id = $1", {game_id});

    return true;
}

/**
 * Tell the members with games of an account about it
 */
void ansekai::network::homes::push_user(Database &database, const std::string &user_id)
{
    for (const auto &row : database.query("SELECT DISTINCT home FROM games WHERE owner_id = $1 AND home <> '' AND home <> (SELECT node_name FROM site_settings)", {user_id}))
    {
        if (!down(*row[0]))
        {
            deliver_account(database, user_id, *row[0]);
        }
    }
}

/**
 * Give one home the account as it is now
 */
bool ansekai::network::homes::deliver_account(Database &database, const std::string &user_id, const std::string &home)
{
    auto revision = database.query("SELECT account_revision FROM users WHERE id = $1", {user_id});

    if (revision.empty() || !ansekai::office::round::may_tell(database, user_id, home))
    {
        return false;
    }

    json user = user_json(database, user_id);
    auto answer = call_member(home, "POST", "/api/network/users", user.dump(), "application/json", member_ticket("user", user_id, std::string(kMainTicket), home, kForwardTicket));

    if (!answer || answer->status != 200 || !took_everything(user, *answer))
    {
        return false;
    }

    // The revision read before the call, a change that came meanwhile goes in the next round
    database.query("INSERT INTO account_deliveries (user_id, home, revision) VALUES ($1, $2, $3::bigint) "
                   "ON CONFLICT (user_id, home) DO UPDATE SET revision = GREATEST(account_deliveries.revision, $3::bigint)",
                   {user_id, home, *revision.front()[0]});

    return true;
}

/**
 * Is the home of a game down
 */
bool ansekai::network::homes::down(const std::string &home)
{
    if (out(home))
    {
        return true;
    }

    auto health = ansekai::network::gossip::health();
    auto found = health.find(home);

    return found != health.end() && found->second.status == "dead";
}

/**
 * The jobs of the main
 */
void ansekai::network::homes::run(std::stop_token stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    uint64_t rounds = 0;

    while (!stop.stop_requested())
    {
        try
        {
            if (ansekai::site::settings()->role == "main" && !ansekai::site::settings()->network_id.empty())
            {
                sweep_pending(ansekai::db::thread_connection());

                // A home that was down when a plan or a hold changed gets the account as it is now
                for (const auto &row : ansekai::db::thread_connection().query(
                         "SELECT DISTINCT g.owner_id::text, g.home FROM games g JOIN users u ON u.id = g.owner_id "
                         "LEFT JOIN account_deliveries d ON d.user_id = g.owner_id AND d.home = g.home "
                         "WHERE g.home <> '' AND g.home <> (SELECT node_name FROM site_settings) AND g.state = 'ready' AND g.purged_at IS NULL "
                         "AND (d.revision IS NULL OR d.revision < u.account_revision)"))
                {
                    if (!down(*row[1]))
                    {
                        deliver_account(ansekai::db::thread_connection(), *row[0], *row[1]);
                    }
                }

                // A home that was down when its game was deleted hears it now
                for (const auto &row : ansekai::db::thread_connection().query("SELECT home, id, owner_id FROM games WHERE deleted_at IS NOT NULL AND NOT home_stopped"))
                {
                    stop_remote(ansekai::db::thread_connection(), *row[0], *row[1], *row[2]);
                }
            }

            if (ansekai::site::settings()->setup_done)
            {
                load_members(ansekai::db::thread_connection());
                purge_deleted(ansekai::db::thread_connection());
            }

            // A node that was away when the main changed the key of gossip asks for it, at start and once a minute,
            // and every member writes where the others are for its firewall
            if (rounds++ % kKeyRounds == 0)
            {
                if (ansekai::site::settings()->role == "node")
                {
                    ansekai::network::refresh_key(ansekai::db::thread_connection());
                }

                ansekai::network::write_members(ansekai::db::thread_connection());
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "network jobs failed: " << error.what() << std::endl;
        }

        std::unique_lock lock(mutex);
        wake.wait_for(lock, stop, kJobPeriod, [] { return false; });
    }
}

/**
 * Add the routes
 */
void ansekai::network::homes::add_routes(Router &router)
{
    router.add("GET", "/api/regions", [](const Request &request) { return regions(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/ticket", [](const Request &request) { return panel_ticket(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/games", [](const Request &request) { return node_create(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/games/drop", [](const Request &request) { return node_drop(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/games/stop", [](const Request &request) { return node_stop(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/users", [](const Request &request) { return node_user(request); }, RouteMode::Blocking);
    ansekai::players::add_client_route(router, "GET", "/api/network/home", [](const Request &request) { return home_of(request); });

    // The smallest answer there is, a browser times it to learn how far a region is
    router.add("GET", "/api/network/ping", [](const Request &)
    {
        return ansekai::players::client_cors({.body = "{}", .headers = {{"Cache-Control", "no-store"}}});
    });
    ansekai::players::add_client_preflight(router, "/api/network/ping");
}
