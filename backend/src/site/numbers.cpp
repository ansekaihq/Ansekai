#include "anteiku/site/site.hpp"

#include "anteiku/network/gossip.hpp"
#include "anteiku/network/homes.hpp"
#include "anteiku/realtime/hub.hpp"

#include <nlohmann/json.hpp>

#include <iostream>
#include <mutex>
#include <optional>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using json = nlohmann::json;

namespace
{
    // What the main heard from the whole network at the last minute
    struct Numbers
    {
        int64_t online = 0;
        int64_t matches = 0;
    };

    std::mutex numbers_mutex;
    std::optional<Numbers> last_numbers;

    int64_t count(Database &database, const std::string &sql)
    {
        return std::stoll(*database.query(sql).front()[0]);
    }

    // The numbers of this server alone: its live clients, and the rooms of its games that opened in the last day wherever they ran
    Numbers own(Database &database)
    {
        return {anteiku::realtime::hub().open(), count(database, "SELECT count(*) FROM rooms WHERE created_at > now() - interval '1 day'")};
    }

    // The main asks every member for its numbers, nobody else does
    Response member_numbers(const Request &request)
    {
        auto ticket = anteiku::network::homes::read_ticket(request);

        if (anteiku::site::settings()->role != "node" || !ticket || ticket->user != "-" || ticket->game != "-")
        {
            return error_response(404, "not_found");
        }

        auto numbers = own(anteiku::db::thread_connection());

        return {.body = json{{"online", numbers.online}, {"matches", numbers.matches}}.dump()};
    }

    // The strip under the hero of the landing, null until the main counted once
    Response site_numbers(const Request &)
    {
        auto &database = anteiku::db::thread_connection();
        auto checked = database.query("SELECT COALESCE(sum(checked), 0), COALESCE(sum(down), 0) FROM status_days WHERE day > (now() AT TIME ZONE 'UTC')::date - 90");
        int64_t minutes = std::stoll(*checked.front()[0]);
        int64_t down = std::stoll(*checked.front()[1]);
        std::optional<Numbers> numbers;

        {
            std::lock_guard lock(numbers_mutex);
            numbers = last_numbers;
        }

        return {.body = json{{"online", numbers ? json(numbers->online) : json(nullptr)},
                             {"matches", numbers ? json(numbers->matches) : json(nullptr)},
                             {"games", count(database, "SELECT count(*) FROM games WHERE deleted_at IS NULL AND state = 'ready'")},
                             {"uptime", minutes > 0 ? json(static_cast<double>(minutes - down) / static_cast<double>(minutes)) : json(nullptr)}}
                            .dump()};
    }

    // The games the admin can put on the landing, by name
    Response admin_games(const Request &request)
    {
        if (!anteiku::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json games = json::array();

        for (const auto &row : anteiku::db::thread_connection().query("SELECT id, name FROM games WHERE deleted_at IS NULL AND state = 'ready' ORDER BY lower(name) LIMIT 500"))
        {
            games.push_back({{"id", *row[0]}, {"name", *row[1]}});
        }

        return {.body = json{{"games", games}}.dump()};
    }
} // namespace

/**
 * Count the whole network on the main
 */
void anteiku::site::count_numbers(Database &database)
{
    Numbers total = own(database);
    auto health = anteiku::network::gossip::health();

    for (const auto &row : database.query("SELECT name FROM network_members WHERE role = 'node'"))
    {
        // A member that isn't alive has no clients that count, and a call to it would only wait
        if (auto heard = health.find(*row[0]); heard == health.end() || heard->second.status != "alive")
        {
            continue;
        }

        auto answer = anteiku::network::homes::call_member(*row[0], "GET", "/api/network/numbers", "", "",
                                                           anteiku::network::homes::ticket("-", "-", *row[0], std::chrono::seconds(60)));
        json body = answer && answer->status == 200 ? json::parse(answer->body, nullptr, false) : json();

        if (!body.is_object() || !body.contains("online") || !body["online"].is_number_integer() || !body.contains("matches") || !body["matches"].is_number_integer())
        {
            std::cerr << *row[0] << " didn't tell its numbers" << std::endl;
            continue;
        }

        total.online += body["online"].get<int64_t>();
        total.matches += body["matches"].get<int64_t>();
    }

    std::lock_guard lock(numbers_mutex);
    last_numbers = total;
}

/**
 * Add the routes of the numbers
 */
void anteiku::site::add_numbers_routes(Router &router)
{
    router.add("GET", "/api/site/numbers", [](const Request &request) { return site_numbers(request); }, RouteMode::Blocking);
    router.add("GET", "/api/network/numbers", [](const Request &request) { return member_numbers(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/games", [](const Request &request) { return admin_games(request); }, RouteMode::Blocking);
}
