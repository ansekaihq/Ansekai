#include "ansekai/network/rollouts.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kMaxWave = 50;
constexpr int kMaxCanaryMinutes = 7 * 24 * 60;
constexpr int kSteadyChecks = 30; // A node nobody asked is done once gossip showed it on the release this often in a row, seven minutes and a half: one whose
                                  // health check fails runs the release too until it goes back, and that check may take minutes

namespace
{
    struct Release
    {
        int64_t sequence;
        std::string version;
    };

    struct Member
    {
        std::string name;
        std::string state;
        std::string progress;
        int64_t ask_id;
        int64_t finished_at; // Milliseconds since 1970, 0 until it is done
    };

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    int64_t number(const std::optional<std::string> &value)
    {
        int64_t result = 0;

        if (value)
        {
            std::from_chars(value->data(), value->data() + value->size(), result);
        }

        return result;
    }

    using Health = std::map<std::string, ansekai::network::gossip::Health>;

    // Whether gossip hears a member and it says it runs the release, or a newer one
    bool runs(const Health &health, const std::string &name, int64_t sequence)
    {
        auto found = health.find(name);

        return found != health.end() && found->second.status != "dead" && ansekai::network::protocol::release_of(found->second.software) >= sequence;
    }

    // Whether a member ran the release at enough checks in a row
    bool steady(const std::string &name, int64_t sequence, bool on_it)
    {
        static std::map<std::string, std::pair<int64_t, int>> seen; // Only the thread of the rollout comes here

        auto &[of, checks] = seen[name];

        checks = on_it ? (of == sequence ? checks + 1 : 1) : 0;
        of = sequence;

        return checks >= kSteadyChecks;
    }

    // The newest release the main signed and runs itself, release.sh points latest.json at it once it answered here
    std::optional<Release> latest(const ansekai::core::Config &config)
    {
        std::ifstream file(std::filesystem::path(config.releases_path) / "latest.json");
        json manifest = file ? json::parse(file, nullptr, false) : json();

        if (!manifest.is_object() || !manifest.contains("sequence") || !manifest["sequence"].is_number_integer() || !manifest.contains("version") ||
            !manifest["version"].is_string())
        {
            return std::nullopt;
        }

        return Release{manifest["sequence"].get<int64_t>(), manifest["version"].get<std::string>()};
    }

    // A new release replaces the rollout that still goes on, its nodes take the newest anyway
    // The canary is the node with the fewest games, a failure there touches the fewest players
    void open_rollout(Database &database, const Release &release)
    {
        Transaction transaction(database);

        database.query("UPDATE rollouts SET state = 'replaced', finished_at = now() WHERE state IN ('running', 'paused', 'failed')");
        database.query("INSERT INTO rollouts (sequence, version, wave, canary_minutes) "
                       "SELECT $1::bigint, $2, COALESCE((SELECT wave FROM rollouts ORDER BY sequence DESC LIMIT 1), 5), "
                       "COALESCE((SELECT canary_minutes FROM rollouts ORDER BY sequence DESC LIMIT 1), 30)",
                       {std::to_string(release.sequence), release.version});
        database.query("INSERT INTO rollout_members (sequence, name, position) "
                       "SELECT $1::bigint, m.name, row_number() OVER (ORDER BY (SELECT count(*) FROM games g WHERE g.home = m.name), m.joined_at, m.name) "
                       "FROM network_members m WHERE m.role = 'node'",
                       {std::to_string(release.sequence)});
        transaction.commit();

        std::cout << "rollout of release " << release.version << " (sequence " << release.sequence << ") started" << std::endl;
    }

    void set_member(Database &database, int64_t sequence, const std::string &name, const std::string &state, const std::string &message)
    {
        database.query("UPDATE rollout_members SET state = $3, message = $4, finished_at = CASE WHEN $3 IN ('done', 'failed', 'skipped') THEN now() END "
                       "WHERE sequence = $1::bigint AND name = $2",
                       {std::to_string(sequence), name, state, message});
    }

    // Ask a node to take the release, a node that doesn't answer is asked again on the next check
    void ask(Database &database, int64_t sequence, const std::string &name)
    {
        int64_t id = now_ms();
        auto answer = ansekai::network::homes::call_member(name, "POST", "/api/network/release/take", json{{"sequence", sequence}, {"id", id}}.dump(), "application/json",
                                                           ansekai::network::homes::ticket("-", "-", name, std::chrono::seconds(60)));

        if (answer && answer->status == 200)
        {
            database.query("UPDATE rollout_members SET state = 'asked', progress = '', message = '', ask_id = $3::bigint, asked_at = now() "
                           "WHERE sequence = $1::bigint AND name = $2",
                           {std::to_string(sequence), name, std::to_string(id)});
        }
        else if (answer && answer->status == 404)
        {
            // A build from before rollouts has no route for it, ship.sh takes the release there once
            set_member(database, sequence, name, "failed", "old_build");
            database.query("UPDATE rollouts SET state = 'failed' WHERE sequence = $1::bigint AND state = 'running'", {std::to_string(sequence)});
        }
        else
        {
            database.query("UPDATE rollout_members SET message = 'unreachable' WHERE sequence = $1::bigint AND name = $2", {std::to_string(sequence), name});
        }
    }

    // What an asked node does: the state ansekai-release take writes there. It says done after the node passed its health check, gossip alone
    // shows the release while that check still runs; a failure stops the rollout
    void follow(Database &database, int64_t sequence, const Member &member, bool on_it)
    {
        auto answer = ansekai::network::homes::call_member(member.name, "GET", "/api/network/release/take", "", "",
                                                           ansekai::network::homes::ticket("-", "-", member.name, std::chrono::seconds(60)));
        json state = answer && answer->status == 200 ? ansekai::core::parse_json(answer->body) : json();

        // A node that restarts to install doesn't answer for a while, gossip tells when it runs the release
        // It says what it wants: a field of another kind is one that isn't there
        auto text = [&state](const char *name, std::size_t most) { return state.contains(name) && state[name].is_string() ? state[name].get<std::string>().substr(0, most) : std::string(); };

        if (!state.is_object() || !state.contains("id") || !state["id"].is_number_integer() || state["id"].get<int64_t>() != member.ask_id)
        {
            return;
        }

        std::string progress = text("state", 40);
        int64_t has = state.contains("sequence") && state["sequence"].is_number_integer() ? state["sequence"].get<int64_t>() : 0;

        // Nothing to take is good news when the node has the release already, an older release.sh doesn't say which one it has
        if ((progress == "done" || progress == "nothing") && (has >= sequence || (has == 0 && on_it)))
        {
            set_member(database, sequence, member.name, "done", "");
        }
        else if (progress == "failed" || progress == "held" || progress == "nothing" || progress == "done")
        {
            // Done with an older one: the main didn't answer the node and a member behind it did
            set_member(database, sequence, member.name, "failed", progress == "failed" ? text("message", 500) : progress == "done" ? "nothing" : progress);
            database.query("UPDATE rollouts SET state = 'failed' WHERE sequence = $1::bigint AND state = 'running'", {std::to_string(sequence)});
        }
        else if (progress != member.progress)
        {
            database.query("UPDATE rollout_members SET progress = $3 WHERE sequence = $1::bigint AND name = $2", {std::to_string(sequence), member.name, progress});
        }
    }

    // A rollout that failed goes on once no node of it is failed any more
    void unblock(Database &database, int64_t sequence)
    {
        database.query("UPDATE rollouts SET state = 'running' WHERE sequence = $1::bigint AND state = 'failed' "
                       "AND NOT EXISTS (SELECT 1 FROM rollout_members WHERE sequence = $1::bigint AND state = 'failed')",
                       {std::to_string(sequence)});
    }

    std::vector<Member> members_of(Database &database, int64_t sequence)
    {
        std::vector<Member> members;

        for (const auto &row : database.query("SELECT name, state, progress, ask_id, COALESCE((extract(epoch FROM finished_at) * 1000)::bigint, 0) "
                                              "FROM rollout_members WHERE sequence = $1::bigint ORDER BY position",
                                              {std::to_string(sequence)}))
        {
            members.push_back({*row[0], *row[1], *row[2], number(row[3]), number(row[4])});
        }

        return members;
    }

    // One check of the rollout that goes on
    void step(Database &database, const ansekai::core::Config &config)
    {
        auto release = latest(config);
        auto newest = database.query("SELECT COALESCE(max(sequence), 0) FROM rollouts");

        if (release && release->sequence > number(newest.front()[0]))
        {
            open_rollout(database, *release);
        }

        auto rows = database.query("SELECT sequence, state, wave, canary_minutes FROM rollouts WHERE state IN ('running', 'paused', 'failed') ORDER BY sequence DESC LIMIT 1");

        if (rows.empty())
        {
            return;
        }

        int64_t sequence = number(rows.front()[0]);
        std::string text = std::to_string(sequence);
        auto health = ansekai::network::gossip::health();

        // A node is done when it says its install is, or when gossip shows it on this release or a newer one for a while: it got it on its own start or
        // from ship.sh
        for (const auto &member : members_of(database, sequence))
        {
            auto found = health.find(member.name);
            bool open = member.state == "waiting" || member.state == "asked" || member.state == "failed";

            if (!open)
            {
                continue;
            }

            bool on_it = runs(health, member.name, sequence);
            bool stays = steady(member.name, sequence, on_it);

            if (database.query("SELECT 1 FROM network_members WHERE name = $1", {member.name}).empty())
            {
                set_member(database, sequence, member.name, "skipped", "removed");
            }
            else if (stays)
            {
                set_member(database, sequence, member.name, "done", "");
            }
            else if (member.state == "asked" && (found == health.end() || found->second.status != "dead"))
            {
                // One node that answers nonsense stops nothing for the others
                try
                {
                    follow(database, sequence, member, on_it);
                }
                catch (const std::exception &error)
                {
                    std::cerr << "the rollout couldn't follow " << member.name << ": " << error.what() << std::endl;
                }
            }
        }

        // A failed node that came up on the release by itself, like after a restart, lets the rollout go on
        unblock(database, sequence);

        // A paused or failed rollout only watches, nothing new is asked
        rows = database.query("SELECT state, wave, canary_minutes FROM rollouts WHERE sequence = $1::bigint", {text});

        if (*rows.front()[0] != "running")
        {
            return;
        }

        auto members = members_of(database, sequence);
        int64_t wave = std::max<int64_t>(1, number(rows.front()[1]));
        int64_t canary_ms = number(rows.front()[2]) * 60000;

        if (std::ranges::all_of(members, [](const Member &member) { return member.state == "done" || member.state == "skipped"; }))
        {
            database.query("UPDATE rollouts SET state = 'done', finished_at = now() WHERE sequence = $1::bigint", {text});
            std::cout << "rollout of release sequence " << sequence << " is done" << std::endl;
            return;
        }

        // The canary goes alone, the rest waits until a node ran the release for a while
        int64_t first_done = 0;

        for (const auto &member : members)
        {
            if (member.state == "done" && (first_done == 0 || member.finished_at < first_done))
            {
                first_done = member.finished_at;
            }
        }

        if (first_done == 0)
        {
            auto canary = std::ranges::find_if(members, [](const Member &member) { return member.state != "skipped"; });

            if (canary != members.end() && canary->state == "waiting")
            {
                ask(database, sequence, canary->name);
            }

            return;
        }

        if (now_ms() - first_done < canary_ms)
        {
            return;
        }

        // A canary that came up and died later, or went back by hand, is no reason to go on: one of the nodes that took the release still runs it
        if (std::ranges::none_of(members, [&](const Member &member) { return member.state == "done" && runs(health, member.name, sequence); }))
        {
            return;
        }

        int64_t asked = std::ranges::count_if(members, [](const Member &member) { return member.state == "asked"; });

        for (const auto &member : members)
        {
            if (asked >= wave)
            {
                break;
            }

            if (member.state == "waiting")
            {
                ask(database, sequence, member.name);
                asked++;
            }
        }
    }

    std::optional<std::string> member_name(const json &body)
    {
        return body.contains("name") && body["name"].is_string() ? std::optional(body["name"].get<std::string>()) : std::nullopt;
    }

    Response admin_rollout(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        auto settings = ansekai::site::settings();
        json body = {{"role", settings->role}, {"software", ansekai::network::protocol::software()}, {"rollout", nullptr}};
        auto rows = database.query("SELECT sequence, version, state, wave, canary_minutes, (extract(epoch FROM started_at) * 1000)::bigint, "
                                   "COALESCE((extract(epoch FROM finished_at) * 1000)::bigint, 0) FROM rollouts ORDER BY sequence DESC LIMIT 1");

        if (rows.empty())
        {
            return {.body = body.dump()};
        }

        const auto &row = rows.front();
        auto health = ansekai::network::gossip::health();
        json members = json::array();

        for (const auto &member : database.query("SELECT name, state, progress, message, COALESCE((extract(epoch FROM asked_at) * 1000)::bigint, 0), "
                                                 "COALESCE((extract(epoch FROM finished_at) * 1000)::bigint, 0) FROM rollout_members WHERE sequence = $1::bigint ORDER BY position",
                                                 {*row[0]}))
        {
            auto found = health.find(*member[0]);
            bool draining = found != health.end() && found->second.update != 0;

            members.push_back({{"name", *member[0]},
                               {"state", *member[1]},
                               {"progress", *member[2]},
                               {"message", *member[3]},
                               {"askedAt", number(member[4])},
                               {"finishedAt", number(member[5])},
                               {"software", found != health.end() ? found->second.software : ""},
                               {"status", found != health.end() ? found->second.status : "unknown"},
                               {"update", draining ? json{{"deadline", found->second.update}, {"rooms", found->second.rooms}} : json(nullptr)}});
        }

        body["rollout"] = {{"sequence", number(row[0])}, {"version", *row[1]},       {"state", *row[2]},         {"wave", number(row[3])},
                           {"canaryMinutes", number(row[4])}, {"startedAt", number(row[5])}, {"finishedAt", number(row[6])}, {"members", members}};

        return {.body = body.dump()};
    }

    // Pause, go on, try a failed node again, skip a node, or change how many go at once and how long the canary runs alone
    Response admin_change(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string action = body.is_object() ? body.value("action", "") : "";
        auto &database = ansekai::db::thread_connection();
        auto rows = database.query("SELECT sequence, state FROM rollouts WHERE state IN ('running', 'paused', 'failed') ORDER BY sequence DESC LIMIT 1");

        if (rows.empty())
        {
            return error_response(409, "no_rollout");
        }

        int64_t sequence = number(rows.front()[0]);
        std::string text = std::to_string(sequence);
        std::string state = *rows.front()[1];

        if (action == "pause" || action == "resume")
        {
            if (state == "failed")
            {
                return error_response(409, "rollout_failed");
            }

            database.query("UPDATE rollouts SET state = $2 WHERE sequence = $1::bigint", {text, action == "pause" ? "paused" : "running"});
        }
        else if (action == "retry" || action == "skip")
        {
            auto name = member_name(body);
            std::string from = action == "retry" ? "state = 'failed'" : "state IN ('waiting', 'asked', 'failed')";

            if (!name || database.query("UPDATE rollout_members SET state = $3, progress = '', message = '', finished_at = CASE WHEN $3 = 'skipped' THEN now() END "
                                        "WHERE sequence = $1::bigint AND name = $2 AND " + from + " RETURNING 1",
                                        {text, *name, action == "retry" ? "waiting" : "skipped"})
                             .empty())
            {
                return error_response(404, "member_not_found");
            }

            unblock(database, sequence);
        }
        else if (action == "settings")
        {
            bool valid = body.contains("wave") && body["wave"].is_number_integer() && body.contains("canaryMinutes") && body["canaryMinutes"].is_number_integer();
            int64_t wave = valid ? body["wave"].get<int64_t>() : 0;
            int64_t canary = valid ? body["canaryMinutes"].get<int64_t>() : -1;

            if (wave < 1 || wave > kMaxWave || canary < 0 || canary > kMaxCanaryMinutes)
            {
                return error_response(400, "invalid_settings");
            }

            database.query("UPDATE rollouts SET wave = $2::int, canary_minutes = $3::int WHERE sequence = $1::bigint", {text, std::to_string(wave), std::to_string(canary)});
        }
        else
        {
            return error_response(400, "invalid_action");
        }

        return admin_rollout(request);
    }
} // namespace

/**
 * The release a node takes without being asked
 */
std::optional<int64_t> ansekai::network::rollouts::approved(Database &database)
{
    // Through when every node took it or was skipped, or while it goes out and the canary had its time. One where every node was skipped ran nowhere,
    // a main without nodes has nobody to wait for
    auto rows = database.query("SELECT sequence FROM rollouts r WHERE "
                               "(state = 'done' AND (EXISTS (SELECT 1 FROM rollout_members m WHERE m.sequence = r.sequence AND m.state = 'done') "
                               "OR NOT EXISTS (SELECT 1 FROM rollout_members m WHERE m.sequence = r.sequence))) "
                               "OR (state = 'running' AND EXISTS (SELECT 1 FROM rollout_members m WHERE m.sequence = r.sequence AND m.state = 'done' "
                               "AND m.finished_at <= now() - make_interval(mins => r.canary_minutes))) "
                               "ORDER BY sequence DESC LIMIT 1");

    return rows.empty() ? std::nullopt : std::optional(number(rows.front()[0]));
}

/**
 * Whether the newest release was stopped
 */
bool ansekai::network::rollouts::stopped(Database &database)
{
    auto rows = database.query("SELECT state FROM rollouts ORDER BY sequence DESC LIMIT 1");

    return !rows.empty() && (*rows.front()[0] == "paused" || *rows.front()[0] == "failed");
}

/**
 * Watch the releases of the main
 */
void ansekai::network::rollouts::run(std::stop_token stop, const core::Config &config)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::chrono::seconds period(config.rollout_check_seconds);

    while (!stop.stop_requested())
    {
        try
        {
            auto settings = ansekai::site::settings();

            if (settings->setup_done && settings->role == "main" && !settings->network_id.empty())
            {
                step(ansekai::db::thread_connection(), config);
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "rollout check failed: " << error.what() << std::endl;
        }

        std::unique_lock lock(mutex);
        wake.wait_for(lock, stop, period, [] { return false; });
    }
}

/**
 * Add the routes
 */
void ansekai::network::rollouts::add_routes(Router &router)
{
    router.add("GET", "/api/admin/network/rollout", [](const Request &request) { return admin_rollout(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/rollout", [](const Request &request) { return admin_change(request); }, RouteMode::Blocking);
}
