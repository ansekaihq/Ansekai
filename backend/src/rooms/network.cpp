#include "ansekai/rooms/network.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/logs/logs.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/plugins/vm.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/matching.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/cpu.hpp"
#include "ansekai/usage/usage.hpp"

#include <curl/curl.h>

#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::rooms::network::Failure;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kMemberHeader = "X-Ansekai-Member";
constexpr std::string_view kTimeHeader = "X-Ansekai-Member-Time";
constexpr std::string_view kSignHeader = "X-Ansekai-Member-Sign";
constexpr int64_t kSignatureLife = 60; // Seconds a signed call stays good, clocks of servers are close enough for this
constexpr long kConnectSeconds = 3;
constexpr long kTimeoutSeconds = 10;
constexpr std::chrono::milliseconds kRound(250);
constexpr int kBeatRounds = 4;  // A beat every second
constexpr int kLostRounds = 20; // Rooms whose server went quiet are looked for every five seconds
constexpr const char *kLostAfter = "30 seconds";

// The code that runs a call of a room on another server here, with the rules of a plugin and in a transaction of its own
constexpr const char *kBridge = R"(
ansekai.rpc("bridge", function(ctx, params)
  local space = ansekai[params.module]
  local call = space and space[params.name]

  if type(call) ~= "function" then
    return { error = "there is no such call" }
  end

  local results = table.pack(pcall(call, table.unpack(params.arguments, 1, params.count)))

  if not results[1] then
    return { error = tostring(results[2]) }
  end

  local values = {}

  for index = 2, results.n do
    values[tostring(index - 1)] = results[index]
  end

  return { n = results.n - 1, values = values }
end)
)";

namespace
{
    const std::set<std::string, std::less<>> kModules = {"data", "realtime", "storage", "cache", "rooms"};

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string signed_text(std::string_view member, std::string_view time, std::string_view path, std::string_view body)
    {
        return std::string(member) + "\n" + std::string(time) + "\n" + std::string(path) + "\n" + std::string(body);
    }

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);

        return size * count;
    }

    // One handle for each thread, it keeps its connections open so the calls of rooms don't pay for TLS every time
    CURL *handle()
    {
        thread_local std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);

        curl_easy_reset(curl.get());

        return curl.get();
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::shared_ptr<const std::string> bridge()
    {
        static auto bytecode = std::make_shared<const std::string>(ansekai::plugins::compile(kBridge).bytecode);

        return bytecode;
    }

    // A room of another server reaches the data of its game, one call is one transaction
    Response home_call(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = json::parse(request.body, nullptr, false);

        if (!member || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        std::string module = text_field(body, "module");
        std::string game = text_field(body, "game");
        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT template_name FROM rooms WHERE id = $1 AND game_id = $2 AND node = $3 AND open", {text_field(body, "room"), game, *member});

        if (rows.empty())
        {
            return error_response(404, "room_not_found");
        }

        if (!kModules.contains(module) || !body.contains("arguments") || !body["arguments"].is_array())
        {
            return error_response(400, "invalid_request");
        }

        auto access = ansekai::players::find_access_by_id(database, game, "plugins");

        if (!access)
        {
            return error_response(404, "room_not_found");
        }

        ansekai::usage::cpu::Scope cpu(game);
        std::string plugin = "room " + *rows.front()[0];
        json params = {{"module", module}, {"name", text_field(body, "name")}, {"arguments", body["arguments"]}, {"count", body["arguments"].size()}};
        ansekai::plugins::RunResult result;

        {
            Transaction transaction(database);
            ansekai::realtime::HeldChanges changes;

            result = ansekai::plugins::run({*access, plugin, *bridge(), "rpc", "bridge", std::move(params), std::nullopt});

            if (result.outcome == ansekai::plugins::Outcome::Done && !result.value.contains("error"))
            {
                try
                {
                    transaction.commit();
                    changes.release();
                }
                catch (const DatabaseError &)
                {
                    return {.body = json{{"error", "the database refused the changes"}}.dump()};
                }
            }
        }

        if (result.outcome != ansekai::plugins::Outcome::Done)
        {
            return {.body = json{{"error", result.error.empty() ? "the call failed" : result.error}}.dump()};
        }

        return {.body = result.value.dump()};
    }

    // What a server that runs rooms of games here tells about them
    Response home_beat(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = json::parse(request.body, nullptr, false);

        if (!member || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        std::vector<ansekai::logs::Line> lines;
        json close = json::array();

        auto take = [&](const json &entry, const std::string &game, const std::string &template_name)
        {
            const json &usage = entry.contains("usage") && entry["usage"].is_object() ? entry["usage"] : json::object();

            ansekai::usage::meter().add_ticks(game, usage.value("ticks", int64_t(0)), usage.value("errors", int64_t(0)), usage.value("micros", int64_t(0)),
                                              usage.value("cpuMicros", int64_t(0)));
            ansekai::usage::meter().add_loop_memory(game, usage.value("byteSeconds", int64_t(0)));

            for (const json &line : entry.value("logs", json::array()))
            {
                lines.push_back({game, template_name, line.value("failed", false), line.value("message", std::string())});
            }
        };

        for (const json &entry : body.value("rooms", json::array()))
        {
            std::string id = text_field(entry, "id");
            auto rows = database.query("UPDATE rooms SET players = $3, beat_at = now() WHERE id = $1 AND node = $2 AND open RETURNING game_id, template_name, close_request",
                                       {id, *member, std::to_string(entry.value("players", 0))});

            // A room the home doesn't know as open anymore ends there too
            if (rows.empty())
            {
                close.push_back({{"id", id}, {"reason", "the home closed it"}});
                continue;
            }

            take(entry, *rows.front()[0], *rows.front()[1]);

            if (rows.front()[2])
            {
                close.push_back({{"id", id}, {"reason", *rows.front()[2]}});
            }
        }

        for (const json &end : body.value("ended", json::array()))
        {
            json result = end.contains("result") ? end["result"] : json(nullptr);
            auto rows = database.query("UPDATE rooms SET open = false, closed_at = COALESCE(closed_at, now()), close_reason = COALESCE(close_reason, $3), result = $4::jsonb, players = 0 "
                                       "WHERE id = $1 AND node = $2 RETURNING game_id, template_name",
                                       {text_field(end, "id"), *member, text_field(end, "reason"), result.dump()});

            if (!rows.empty())
            {
                take(end, *rows.front()[0], *rows.front()[1]);
            }
        }

        if (!lines.empty())
        {
            ansekai::logs::write(database, "room", lines);
        }

        return {.body = json{{"close", close}}.dump()};
    }

    // The home of a game opens a room here
    Response room_start(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = json::parse(request.body, nullptr, false);

        if (!member || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        auto started = ansekai::rooms::start_remote(body, *member);

        return started ? Response{.status = 201, .body = "{}"} : error_response(400, started.error());
    }

    Response room_join(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::rooms::network::caller(request) || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        auto entry = ansekai::rooms::join(text_field(body, "game"), text_field(body, "room"), text_field(body, "player"));

        if (!entry)
        {
            return error_response(entry.error() == "room_not_found" ? 404 : entry.error() == "room_full" ? 409 : 403, entry.error());
        }

        return {.body = json{{"ticket", entry->ticket}, {"webtransport", entry->webtransport}}.dump()};
    }

    Response room_add(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::rooms::network::caller(request) || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        bool added = ansekai::rooms::add_player(ansekai::db::thread_connection(), text_field(body, "game"), text_field(body, "room"), text_field(body, "player"));

        return added ? Response{.body = "{}"} : error_response(404, "room_not_found");
    }

    Response room_close(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::rooms::network::caller(request) || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        ansekai::rooms::close_here(text_field(body, "room"), text_field(body, "reason"));

        return {.body = "{}"};
    }

    // Rooms of other servers tell their homes how they are, a home that didn't take it gets it with the next beat
    void send_beats()
    {
        for (auto &[home, beat] : ansekai::rooms::collect_beats())
        {
            auto answer = ansekai::rooms::network::call(home, "/api/network/rooms/beat", beat);

            if (!answer)
            {
                ansekai::rooms::return_beat(home, beat);
                continue;
            }

            for (const json &close : answer->value("close", json::array()))
            {
                ansekai::rooms::close_here(text_field(close, "id"), text_field(close, "reason"));
            }
        }
    }
} // namespace

namespace
{
    // The answer of a member, the same over HTTP and over the transport of the network
    std::expected<json, Failure> finish(long status, const std::string &answer)
    {
        json parsed = json::parse(answer, nullptr, false);

        if (status < 200 || status >= 300)
        {
            return std::unexpected(Failure{status, parsed.is_discarded() ? json(nullptr) : parsed});
        }

        return parsed.is_discarded() ? json::object() : parsed;
    }
} // namespace

/**
 * Sign and send a call to a member
 */
std::expected<json, Failure> ansekai::rooms::network::call(const std::string &member, std::string_view path, const json &body)
{
    auto settings = ansekai::site::settings();
    std::string text = body.dump(-1, ' ', false, json::error_handler_t::replace);
    std::string time = std::to_string(now_seconds());
    std::string sign = ansekai::auth::hmac_sha256_hex(settings->gossip_key, signed_text(settings->node_name, time, path, text));
    std::string url = address(member) + std::string(path);
    std::string answer;
    long status = 0;

    // The transport of the network first, HTTP when it can't take the call
    if (auto peer = ansekai::network::peers::call(member, "POST", path, {{std::string(kMemberHeader), settings->node_name}, {std::string(kTimeHeader), time}, {std::string(kSignHeader), sign}},
                                                  text, "application/json"))
    {
        return finish(peer->status, peer->body);
    }

    CURL *curl = handle();
    curl_slist *list = curl_slist_append(nullptr, "Content-Type: application/json");

    list = curl_slist_append(list, (std::string(kMemberHeader) + ": " + settings->node_name).c_str());
    list = curl_slist_append(list, (std::string(kTimeHeader) + ": " + time).c_str());
    list = curl_slist_append(list, (std::string(kSignHeader) + ": " + sign).c_str());

    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, text.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(text.size()));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, kConnectSeconds);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, kTimeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &answer);

    if (curl_easy_perform(curl) != CURLE_OK)
    {
        return std::unexpected(Failure{0, nullptr});
    }

    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    return finish(status, answer);
}

/**
 * The member that signed a call
 */
std::optional<std::string> ansekai::rooms::network::caller(const Request &request)
{
    auto settings = ansekai::site::settings();
    std::string member(request.header(kMemberHeader));
    std::string time(request.header(kTimeHeader));
    std::string sign(request.header(kSignHeader));
    int64_t seconds = 0;

    if (member.empty() || settings->gossip_key.empty() || std::from_chars(time.data(), time.data() + time.size(), seconds).ec != std::errc())
    {
        return std::nullopt;
    }

    if (std::abs(now_seconds() - seconds) > kSignatureLife)
    {
        return std::nullopt;
    }

    std::string expected = ansekai::auth::hmac_sha256_hex(settings->gossip_key, signed_text(member, time, request.path, request.body));

    if (!ansekai::auth::same_text(expected, sign))
    {
        return std::nullopt;
    }

    return member;
}

/**
 * A healthy member of a region
 */
std::optional<std::string> ansekai::rooms::network::pick(Database &database, const std::string &region)
{
    auto settings = ansekai::site::settings();
    auto health = ansekai::network::gossip::health();
    std::optional<std::string> best;
    std::optional<std::string> doubtful; // Missed a ping lately, it is only taken when nothing healthy is there
    int64_t fewest = 0;

    // The server of the region with the fewest rooms of this home, the home only knows its own
    for (const auto &row : database.query("SELECT m.name, (SELECT count(*) FROM rooms r WHERE r.node = m.name AND r.open) FROM network_members m "
                                          "WHERE m.region = $1 AND m.name <> $2 ORDER BY m.joined_at",
                                          {region, settings->node_name}))
    {
        auto found = health.find(*row[0]);
        int64_t count = std::stoll(*row[1]);
        std::string status = found != health.end() ? found->second.status : "";

        if (status == "alive" && (!best || count < fewest))
        {
            best = *row[0];
            fewest = count;
        }
        else if (status == "suspect" && !doubtful)
        {
            doubtful = *row[0];
        }
    }

    return best ? best : doubtful;
}

/**
 * The regions of the network
 */
json ansekai::rooms::network::regions(Database &database)
{
    auto settings = ansekai::site::settings();
    auto health = ansekai::network::gossip::health();
    std::map<std::string, json> regions;

    for (const auto &row : database.query("SELECT name, region FROM network_members WHERE region <> '' ORDER BY joined_at"))
    {
        auto found = health.find(*row[0]);
        bool self = *row[0] == settings->node_name;
        bool healthy = self || (found != health.end() && found->second.status == "alive");
        json &region = regions[*row[1]];

        if (region.is_null())
        {
            region = {{"name", *row[1]}, {"servers", 0}, {"healthy", 0}, {"probe", nullptr}};
        }

        region["servers"] = region["servers"].get<int>() + 1;
        region["healthy"] = region["healthy"].get<int>() + (healthy ? 1 : 0);

        // This server answers under the address the client already has, the others under their own
        if (healthy && (self || region["probe"].is_null()))
        {
            region["probe"] = self ? "" : address(*row[0]);
        }
    }

    // A server outside of a network still has its own region, even one without a name
    if (!regions.contains(settings->region))
    {
        regions[settings->region] = {{"name", settings->region}, {"servers", 1}, {"healthy", 1}, {"probe", ""}};
    }

    json list = json::array();

    for (auto &[name, region] : regions)
    {
        list.push_back(std::move(region));
    }

    return list;
}

/**
 * Where clients reach a member
 */
std::string ansekai::rooms::network::address(const std::string &member)
{
    return ansekai::network::url_of(member);
}

/**
 * Beats, lost rooms and matching
 */
void ansekai::rooms::network::run(std::stop_token stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);

    for (int64_t round = 0; !wake.wait_for(lock, stop, kRound, [] { return false; }); round++)
    {
        try
        {
            auto &database = ansekai::db::thread_connection();

            matching::run(database);

            if (round % kBeatRounds == 0)
            {
                send_beats();
            }

            // A room whose server stopped telling about it is gone, its players hear nothing from it anyway
            if (round % kLostRounds == 0)
            {
                database.query(std::string("UPDATE rooms SET open = false, closed_at = now(), close_reason = 'the server of the room stopped answering', players = 0 "
                                           "WHERE open AND node <> $1 AND beat_at < now() - interval '") + kLostAfter + "'",
                               {ansekai::site::settings()->node_name});
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "rooms failed: " << error.what() << std::endl;
        }
    }
}

/**
 * Add the routes that members call on each other
 */
void ansekai::rooms::network::add_routes(Router &router)
{
    auto add = [&router](const char *path, Response (*handler)(const Request &))
    {
        router.add("POST", path, handler, RouteMode::Blocking);
    };

    add("/api/network/rooms/call", home_call);
    add("/api/network/rooms/beat", home_beat);
    add("/api/network/rooms/start", room_start);
    add("/api/network/rooms/join", room_join);
    add("/api/network/rooms/add", room_add);
    add("/api/network/rooms/close", room_close);
}
