#include "ansekai/site/site.hpp"

#include "ansekai/auth/routes.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/rooms/network.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <cctype>
#include <condition_variable>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string_view>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kDownToOpen = 2;       // Minutes in a row a region has nobody before an outage opens, one missed beat of gossip is no outage
constexpr int kGapToCount = 3;       // Minutes without a check before the time counts as one this server didn't run
constexpr int kDays = 90;
constexpr std::size_t kMaxTitle = 120;
constexpr std::size_t kMaxBody = 4000;
constexpr long kHeartbeatSeconds = 5;

namespace
{
    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    bool is_uuid(std::string_view text)
    {
        if (text.size() != 36)
        {
            return false;
        }

        for (std::size_t index = 0; index < text.size(); index++)
        {
            bool dash = index == 8 || index == 13 || index == 18 || index == 23;

            if (dash ? text[index] != '-' : !std::isxdigit(static_cast<unsigned char>(text[index])))
            {
                return false;
            }
        }

        return true;
    }

    // A time this server didn't check counts as down for its region, spread over the days it covers
    void count_gap(Database &database, const std::string &region, const std::string &from, std::chrono::seconds minute)
    {
        database.query("INSERT INTO status_days (region, day, checked, down) "
                       "SELECT $1, day::date, minutes, minutes FROM ("
                       "  SELECT series.at AS day, (EXTRACT(EPOCH FROM LEAST(series.at + interval '1 day', now() AT TIME ZONE 'UTC') - "
                       "    GREATEST(series.at, $2::timestamptz AT TIME ZONE 'UTC')) / $3::int)::int AS minutes "
                       "  FROM generate_series(date_trunc('day', $2::timestamptz AT TIME ZONE 'UTC'), date_trunc('day', now() AT TIME ZONE 'UTC'), interval '1 day') AS series(at)"
                       ") spans WHERE minutes > 0 "
                       "ON CONFLICT (region, day) DO UPDATE SET checked = status_days.checked + EXCLUDED.checked, down = status_days.down + EXCLUDED.down",
                       {region, from, std::to_string(minute.count())});
        database.query("INSERT INTO incidents (kind, cause, region, started_at, ended_at) VALUES ('outage', 'stopped', $1, $2::timestamptz, now())", {region, from});
    }

    std::size_t ignore(char *, std::size_t size, std::size_t count, void *)
    {
        return size * count;
    }

    // An outside service hears this server every minute, the silence is what it watches for
    void beat(const std::string &url)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kHeartbeatSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ignore);
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_perform(curl.get());
    }

    // One minute: every region is up when one of its servers answers, an outage opens after a while and closes when it is back
    void check(Database &database, std::map<std::string, int> &down_for, std::chrono::seconds minute)
    {
        auto settings = ansekai::site::settings();
        auto last = database.query("SELECT to_char(status_checked_at, 'YYYY-MM-DD\"T\"HH24:MI:SS.USOF'), now() - status_checked_at > $1::interval FROM site_settings "
                                   "WHERE status_checked_at IS NOT NULL",
                                   {std::to_string(minute.count() * kGapToCount) + " seconds"});

        if (!last.empty() && *last.front()[1] == "t")
        {
            count_gap(database, settings->region, *last.front()[0], minute);
        }

        // A main that just started reads its members while it starts, a region whose servers gossip hasn't heard of yet isn't down, it is unknown
        auto health = ansekai::network::gossip::health();
        std::set<std::string> unheard;

        for (const auto &row : database.query("SELECT name, region FROM network_members WHERE region <> '' AND name <> $1", {settings->node_name}))
        {
            if (!health.contains(*row[0]))
            {
                unheard.insert(*row[1]);
            }
        }

        for (const json &region : ansekai::rooms::network::regions(database))
        {
            std::string name = region.value("name", "");
            bool up = region.value("healthy", 0) > 0;

            if (!up && unheard.contains(name))
            {
                continue;
            }

            database.query("INSERT INTO status_days (region, day, checked, down) VALUES ($1, (now() AT TIME ZONE 'UTC')::date, 1, $2) "
                           "ON CONFLICT (region, day) DO UPDATE SET checked = status_days.checked + 1, down = status_days.down + EXCLUDED.down",
                           {name, up ? "0" : "1"});

            if (up)
            {
                down_for[name] = 0;
                database.query("UPDATE incidents SET ended_at = now() WHERE cause = 'region_down' AND region = $1 AND ended_at IS NULL", {name});
                continue;
            }

            // Every minute counted down has its incident, the admin sees it; the status shows it once it lasted, a missed beat of gossip stays hidden
            if (++down_for[name] == 1)
            {
                database.query("INSERT INTO incidents (kind, cause, region, started_at, hidden) SELECT 'outage', 'region_down', $1, now(), true "
                               "WHERE NOT EXISTS (SELECT 1 FROM incidents WHERE cause = 'region_down' AND region = $1 AND ended_at IS NULL)",
                               {name});
            }

            if (down_for[name] == kDownToOpen)
            {
                database.query("UPDATE incidents SET hidden = false WHERE cause = 'region_down' AND region = $1 AND ended_at IS NULL", {name});
            }
        }

        database.query("UPDATE site_settings SET status_checked_at = now()");
    }

    json incident_json(const ansekai::db::Row &row)
    {
        return {{"id", *row[0]},
                {"kind", *row[1]},
                {"cause", *row[2]},
                {"title", *row[3]},
                {"body", *row[4]},
                {"region", *row[5]},
                {"startedAt", *row[6]},
                {"endedAt", row[7] ? json(*row[7]) : json(nullptr)},
                {"hidden", *row[8] == "t"}};
    }

    constexpr const char *kIncidentColumns = "id, kind, cause, title, body, region, to_char(started_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                                             "to_char(ended_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), hidden";

    // What the landing shows: the last 90 days, the uptime, the incidents of them and how the network is right now
    Response status(const Request &)
    {
        auto &database = ansekai::db::thread_connection();
        json days = json::array();
        int64_t checked = 0;
        int64_t down = 0;

        for (const auto &row : database.query("SELECT to_char(series.at, 'YYYY-MM-DD'), COALESCE(sum(s.checked), 0), COALESCE(sum(s.down), 0) "
                                              "FROM generate_series((now() AT TIME ZONE 'UTC')::date - $1::int + 1, (now() AT TIME ZONE 'UTC')::date, interval '1 day') AS series(at) "
                                              "LEFT JOIN status_days s ON s.day = series.at::date GROUP BY series.at ORDER BY series.at",
                                              {std::to_string(kDays)}))
        {
            int64_t day_checked = std::stoll(*row[1]);
            int64_t day_down = std::stoll(*row[2]);

            checked += day_checked;
            down += day_down;
            days.push_back({{"day", *row[0]}, {"checked", day_checked}, {"down", day_down}});
        }

        json incidents = json::array();

        for (const auto &row : database.query(std::string("SELECT ") + kIncidentColumns +
                                                  " FROM incidents WHERE NOT hidden AND (ended_at IS NULL OR ended_at > now() - $1::interval) "
                                                  "AND started_at < now() + interval '30 days' ORDER BY started_at DESC LIMIT 200",
                                              {std::to_string(kDays) + " days"}))
        {
            incidents.push_back(incident_json(row));
        }

        auto outages = database.query("SELECT count(*), COALESCE(max(EXTRACT(EPOCH FROM COALESCE(ended_at, now()) - started_at)), 0)::bigint FROM incidents "
                                      "WHERE kind = 'outage' AND NOT hidden AND (ended_at IS NULL OR ended_at > now() - $1::interval) AND started_at <= now()",
                                      {std::to_string(kDays) + " days"});
        bool operational = database.query("SELECT 1 FROM incidents WHERE kind = 'outage' AND NOT hidden AND ended_at IS NULL AND started_at <= now() LIMIT 1").empty();

        return {.body = json{{"days", days},
                             {"uptime", checked > 0 ? json(static_cast<double>(checked - down) / static_cast<double>(checked)) : json(nullptr)},
                             {"incidents", incidents},
                             {"outages", std::stoll(*outages.front()[0])},
                             {"longestSeconds", std::stoll(*outages.front()[1])},
                             {"operational", operational}}
                            .dump()};
    }

    Response admin_list(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json incidents = json::array();

        for (const auto &row : ansekai::db::thread_connection().query(std::string("SELECT ") + kIncidentColumns +
                                                                      " FROM incidents ORDER BY ended_at IS NOT NULL, started_at DESC LIMIT 200"))
        {
            incidents.push_back(incident_json(row));
        }

        // Days counted down that no incident covers, from before every minute opened one: the admin explains them or takes them back
        json unexplained = json::array();

        for (const auto &row : ansekai::db::thread_connection().query(
                 "SELECT d.region, to_char(d.day, 'YYYY-MM-DD'), d.down FROM status_days d WHERE d.down > 0 AND d.day > (now() AT TIME ZONE 'UTC')::date - $1::int "
                 "AND NOT EXISTS (SELECT 1 FROM incidents i WHERE (i.region = d.region OR i.region = '') AND i.started_at < (d.day + 1)::timestamp AT TIME ZONE 'UTC' "
                 "AND COALESCE(i.ended_at, now()) >= d.day::timestamp AT TIME ZONE 'UTC') ORDER BY d.day DESC, d.region",
                 {std::to_string(kDays)}))
        {
            unexplained.push_back({{"region", *row[0]}, {"day", *row[1]}, {"minutes", std::stoll(*row[2])}});
        }

        return {.body = json{{"incidents", incidents}, {"unexplained", unexplained}}.dump()};
    }

    // A new incident or a change of one, an outage of the server itself only takes words
    Response admin_save(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string id = text_field(body, "id");
        std::string kind = text_field(body, "kind");
        std::string title = text_field(body, "title");
        std::string words = text_field(body, "body");
        std::string region = text_field(body, "region");
        std::string started = text_field(body, "startedAt");
        auto ended = body.find("endedAt");

        if (title.size() > kMaxTitle || words.size() > kMaxBody || region.size() > 80)
        {
            return error_response(400, "too_long");
        }

        if (kind != "outage" && kind != "maintenance" && kind != "notice")
        {
            return error_response(400, "invalid_kind");
        }

        if (ended != body.end() && !ended->is_null() && !ended->is_string())
        {
            return error_response(400, "invalid_time");
        }

        std::string ended_text = ended != body.end() && ended->is_string() ? ended->get<std::string>() : "";
        std::string hidden = body.contains("hidden") && body["hidden"].is_boolean() && body["hidden"].get<bool>() ? "true" : "false";
        auto &database = ansekai::db::thread_connection();

        try
        {
            if (id.empty())
            {
                if (title.empty() || started.empty())
                {
                    return error_response(400, "title_and_start");
                }

                auto rows = database.query("INSERT INTO incidents (kind, title, body, region, started_at, ended_at, hidden) "
                                           "VALUES ($1, $2, $3, $4, $5::timestamptz, NULLIF($6, '')::timestamptz, $7::boolean) RETURNING id",
                                           {kind, title, words, region, started, ended_text, hidden});

                return {.status = 201, .body = json{{"id", *rows.front()[0]}}.dump()};
            }

            if (!is_uuid(id))
            {
                return error_response(400, "invalid_request");
            }

            // What the server saw stays as it saw it, the admin only explains it
            auto rows = database.query("UPDATE incidents SET title = $2, body = $3, "
                                       "kind = CASE WHEN cause = '' THEN $4 ELSE kind END, region = CASE WHEN cause = '' THEN $5 ELSE region END, "
                                       "started_at = CASE WHEN cause = '' AND $6 <> '' THEN $6::timestamptz ELSE started_at END, "
                                       "ended_at = CASE WHEN cause = '' THEN NULLIF($7, '')::timestamptz ELSE ended_at END, hidden = $8::boolean "
                                       "WHERE id = $1 RETURNING id",
                                       {id, title, words, kind, region, started, ended_text, hidden});

            if (rows.empty())
            {
                return error_response(404, "incident_not_found");
            }
        }
        catch (const DatabaseError &)
        {
            return error_response(400, "invalid_time");
        }

        return {.body = "{}"};
    }

    Response admin_change(const Request &request, bool remove)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = json::parse(request.body, nullptr, false);
        std::string id = body.is_object() ? text_field(body, "id") : "";

        if (!ansekai::auth::is_json(request) || !is_uuid(id))
        {
            return error_response(400, "invalid_request");
        }

        auto rows = remove ? ansekai::db::thread_connection().query("DELETE FROM incidents WHERE id = $1 RETURNING id", {id})
                           : ansekai::db::thread_connection().query("UPDATE incidents SET ended_at = COALESCE(ended_at, now()) WHERE id = $1 RETURNING id", {id});

        return rows.empty() ? error_response(404, "incident_not_found") : Response{.body = "{}"};
    }

    // Down minutes of a day the admin knows weren't an outage, a test or a move of servers: the day counts as up
    Response admin_clear_day(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = json::parse(request.body, nullptr, false);
        std::string region = body.is_object() ? text_field(body, "region") : "";
        std::string day = body.is_object() ? text_field(body, "day") : "";

        if (!ansekai::auth::is_json(request) || region.empty() || day.size() != 10)
        {
            return error_response(400, "invalid_request");
        }

        try
        {
            auto rows = ansekai::db::thread_connection().query("UPDATE status_days SET down = 0 WHERE region = $1 AND day = $2::date AND down > 0 RETURNING day", {region, day});

            return rows.empty() ? error_response(404, "day_not_found") : Response{.body = "{}"};
        }
        catch (const DatabaseError &)
        {
            return error_response(400, "invalid_request");
        }
    }
} // namespace

/**
 * Check the network every minute on the main
 */
void ansekai::site::run_status(std::stop_token stop, std::chrono::seconds minute)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::map<std::string, int> down_for;

    while (!stop.stop_requested())
    {
        try
        {
            auto settings = ansekai::site::settings();

            if (settings->setup_done && settings->role == "main")
            {
                check(ansekai::db::thread_connection(), down_for, minute);
                ansekai::site::count_numbers(ansekai::db::thread_connection());

                if (!settings->heartbeat_url.empty())
                {
                    beat(settings->heartbeat_url);
                }
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "status check failed: " << error.what() << std::endl;
        }

        std::unique_lock lock(mutex);

        wake.wait_for(lock, stop, minute, [] { return false; });
    }
}

/**
 * Add the routes of the status
 */
void ansekai::site::add_status_routes(Router &router)
{
    router.add("GET", "/api/site/status", [](const Request &request) { return status(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/incidents", [](const Request &request) { return admin_list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/incidents/save", [](const Request &request) { return admin_save(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/incidents/close", [](const Request &request) { return admin_change(request, false); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/incidents/delete", [](const Request &request) { return admin_change(request, true); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/incidents/clear-day", [](const Request &request) { return admin_clear_day(request); }, RouteMode::Blocking);
}
