#include "ansekai/site/site.hpp"

#include "ansekai/games/games.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <chrono>

/**
 * Usings
 */
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

namespace
{
    const auto started = std::chrono::steady_clock::now();

    int64_t count(const std::string &sql, const std::vector<ansekai::db::Value> &values = {})
    {
        return std::stoll(*ansekai::db::thread_connection().query(sql, values).front()[0]);
    }

    // What the network and this server are doing now, the page asks again every few seconds
    Response observe(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto settings = ansekai::site::settings();
        auto health = ansekai::network::gossip::health();
        auto calls = ansekai::network::homes::call_stats();
        json members = json::array();

        for (const auto &row : ansekai::db::thread_connection().query("SELECT name, role, region FROM network_members ORDER BY role, joined_at, name"))
        {
            auto heard = health.find(*row[0]);
            auto called = calls.find(*row[0]);
            json member = {{"name", *row[0]},
                           {"role", *row[1]},
                           {"region", *row[2]},
                           {"self", *row[0] == settings->node_name},
                           {"status", heard != health.end() ? heard->second.status : "unknown"},
                           {"software", heard != health.end() ? heard->second.software : ""},
                           {"games", count("SELECT count(*) FROM games WHERE home = $1 AND deleted_at IS NULL", {*row[0]})}};

            if (called != calls.end())
            {
                member["calls"] = {{"total", called->second.calls},
                                   {"failed", called->second.failed},
                                   {"averageMs", called->second.average_ms},
                                   {"inFlight", called->second.in_flight},
                                   {"leftAlone", called->second.left_alone},
                                   {"lastFailure", called->second.last_failure}};
            }

            members.push_back(std::move(member));
        }

        json body = {
            {"server",
             {{"name", settings->node_name},
              {"role", settings->role},
              {"region", settings->region},
              {"software", ansekai::network::protocol::software()},
              {"format", ansekai::network::protocol::sending()},
              {"uptime", std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count()}}},
            {"games",
             {{"active", count("SELECT count(*) FROM games WHERE deleted_at IS NULL AND state = 'ready'")},
              {"pending", count("SELECT count(*) FROM games WHERE deleted_at IS NULL AND state = 'pending'")},
              {"deleted", count("SELECT count(*) FROM games WHERE deleted_at IS NOT NULL AND purged_at IS NULL")},
              {"purged", count("SELECT count(*) FROM games WHERE purged_at IS NOT NULL")},
              {"held", count("SELECT count(*) FROM games g JOIN users u ON u.id = g.owner_id WHERE g.deleted_at IS NULL AND " ANSEKAI_GAME_STOPPED("g", "u"))},
              {"homeNotTold", count("SELECT count(*) FROM games WHERE deleted_at IS NOT NULL AND NOT home_stopped")}}},
            {"accounts",
             {{"total", count("SELECT count(*) FROM users")},
              {"suspended", count("SELECT count(*) FROM users WHERE status = 'suspended' AND (status_until IS NULL OR status_until > now())")},
              {"banned", count("SELECT count(*) FROM users WHERE status = 'banned' AND (status_until IS NULL OR status_until > now())")}}},
            {"scylla", {{"enabled", ansekai::scylla::enabled()}, {"connected", ansekai::scylla::connected()}, {"lastShared", ansekai::usage::last_shared()}}},
            {"members", members}};

        return {.body = body.dump()};
    }
} // namespace

/**
 * Add the route of the observation page
 */
void ansekai::site::add_observe_routes(Router &router)
{
    router.add("GET", "/api/admin/observe", [](const Request &request) { return observe(request); }, RouteMode::Blocking);
}
