#include "ansekai/office/round.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/billing/catch_up.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/text.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>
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
using ansekai::office::papers::Answer;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
namespace catch_up = ansekai::billing::catch_up;
namespace homes = ansekai::network::homes;
namespace papers = ansekai::office::papers;
namespace rules = ansekai::office::rules;

/**
 * Constants
 */
constexpr std::string_view kHoldsRoute = "/api/network/office/holds";
constexpr const char *kPurpose = "holds";
constexpr int kPage = 1000;                  // Games in one answer of a node
constexpr std::size_t kMostGames = 200'000;  // Of one node. One that says more, or goes on without an end, fills no memory here
constexpr std::size_t kMostPage = 4 * 1024 * 1024; // Bytes
constexpr std::size_t kMostLines = 200;
constexpr int64_t kEarlier = 60 * 60;        // Seconds, everything from this long before the copy counts as made after it: clocks differ
constexpr int64_t kStep = 1'000'000;         // The numbers of new rows go up by this, nothing of the time since the copy got one that high
constexpr std::string_view kTicketMain = "-";
constexpr int64_t kFarthest = 32'503'680'000; // The year 3000
constexpr std::size_t kMostBack = 1000;       // Games of one server that come back by themselves, no server got more between two copies

namespace
{
    std::atomic<bool> busy = false;      // A part waits, or an account is apart
    std::atomic<bool> mails_rest = false; // Those of before the start
    std::string started_at;              // By the clock of the database

    std::mutex wake_mutex;
    std::condition_variable_any wake;
    bool wanted = false;

    Clock::time_point asked_at; // When the members were asked last, only the thread of run() looks at it

    // Who holds a game of a node, as the node tells it
    struct Owner
    {
        std::string id;
        std::string email;
        std::string display_name;
        std::string username;
        std::string plan;
        std::string status;
        int64_t status_until = 0; // Seconds since 1970, 0 for good
        std::string status_reason;
        std::optional<int64_t> limit; // What it may spend above its plan, empty when nothing is limited there
    };

    // Everything one node holds
    struct Holds
    {
        std::vector<rules::Game> games;
        std::map<std::string, std::pair<std::string, int64_t>> told; // The name of each game and when it was made
        std::map<std::string, Owner> owners;
    };

    std::string text(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // A text of a node: no longer than it may be, and nothing in it the database wouldn't take. One answer that can't be written would stop everything after it
    std::string clean(const json &body, const char *name, std::size_t most)
    {
        std::string said = text(body, name);

        std::erase_if(said, [](char letter) { return static_cast<unsigned char>(letter) < 0x20; });

        return ansekai::core::start_of(said, most);
    }

    // A moment of a node, 0 when it is none
    int64_t moment(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();
        int64_t at = body.is_object() && field != body.end() && field->is_number_integer() ? field->get<int64_t>() : 0;

        return at > 0 && at < kFarthest ? at : 0;
    }

    void refresh_busy(Database &database)
    {
        busy = !database.query("SELECT 1 FROM office.parts WHERE state = 'waiting' UNION ALL SELECT 1 FROM office.apart LIMIT 1").empty();
        catch_up::read(database);
    }

    void wake_up()
    {
        {
            std::scoped_lock lock(wake_mutex);

            wanted = true;
        }

        wake.notify_all();
    }

    void set_part(Database &database, const std::string &part, const std::string &server, bool done, const std::string &problem, const json &lines)
    {
        database.query("UPDATE office.parts SET state = $3, problem = $4, lines = $5::jsonb, changed_at = now() WHERE part = $1 AND server = $2",
                       {part, server, done ? "done" : "waiting", problem, lines.dump(-1, ' ', false, json::error_handler_t::replace)});
    }

    bool waits(Database &database, const std::string &part, const std::string &server = "")
    {
        return !database.query("SELECT 1 FROM office.parts WHERE part = $1 AND server = $2 AND state = 'waiting'", {part, server}).empty();
    }

    // --- what a node says it holds

    // The games that live here with their owners, in pages. Only the main asks
    Response holds(const Request &request)
    {
        auto ticket = homes::read_member_ticket(request, kPurpose);
        json body = ansekai::core::parse_json(request.body);

        if (ansekai::site::settings()->role != "node" || !ticket)
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        std::string after = text(body, "after");
        json games = json::array();
        json owners = json::object();

        for (const auto &row : database.query("SELECT g.id, g.name, floor(extract(epoch FROM g.created_at))::bigint, g.api_key, g.region, g.owner_id, g.deleted_at IS NOT NULL, "
                                              "COALESCE(u.email, ''), u.display_name, COALESCE(u.username, ''), u.plan, CASE WHEN u.status_until <= now() THEN 'active' ELSE u.status END, "
                                              "COALESCE(floor(extract(epoch FROM u.status_until))::bigint, 0), u.status_reason, u.spend_rules::text "
                                              "FROM games g JOIN users u ON u.id = g.owner_id WHERE g.home = (SELECT node_name FROM site_settings) AND g.purged_at IS NULL "
                                              "AND ($1 = '' OR g.id > $2) ORDER BY g.id LIMIT $3::int",
                                              {after, ansekai::db::id(after), std::to_string(kPage)}))
        {
            games.push_back({{"id", *row[0]}, {"name", *row[1]}, {"createdAt", std::stoll(*row[2])}, {"key", *row[3]}, {"region", *row[4]}, {"owner", *row[5]}, {"deleted", *row[6] == "t"}});

            const json spend = ansekai::core::parse_json(*row[14]);
            bool card = spend.is_object() && spend.value("enforced", json(false)) == json(true) && !spend.contains("hard") && spend.contains("account");

            owners[*row[5]] = {{"email", *row[7]}, {"displayName", *row[8]}, {"username", *row[9]}, {"plan", *row[10]}, {"status", *row[11]}, {"statusUntil", std::stoll(*row[12])},
                               {"statusReason", *row[13]}, {"limit", card ? spend["account"] : json(nullptr)}};
        }

        bool more = games.size() == static_cast<std::size_t>(kPage);
        json next = more ? games.back()["id"] : json(nullptr);

        return {.body = json{{"games", games}, {"owners", owners}, {"next", next}}.dump(-1, ' ', false, json::error_handler_t::replace)};
    }

    // Nothing when the node didn't answer to the end, all of it in the time between two questions. What isn't an id or a text of the right size is left out, a node
    // may be in wrong hands
    std::optional<Holds> holds_of(const std::string &server)
    {
        Holds all;
        std::string after;
        auto until = Clock::now() + papers::every();

        while (all.games.size() < kMostGames && Clock::now() < until)
        {
            auto answer = homes::call_member(server, "POST", kHoldsRoute, json{{"after", after}}.dump(), "application/json",
                                             homes::member_ticket(kPurpose, std::string(kTicketMain), std::string(kTicketMain), server, std::chrono::seconds(60)));
            json body = answer && answer->status == 200 && answer->body.size() <= kMostPage ? ansekai::core::parse_json(answer->body) : json();

            if (!body.is_object() || !body.contains("games") || !body["games"].is_array() || !body.contains("owners") || !body["owners"].is_object())
            {
                return std::nullopt;
            }

            for (const json &game : body["games"])
            {
                std::string id = text(game, "id");
                std::string owner = text(game, "owner");
                std::string key = clean(game, "key", 128);

                if (!ansekai::core::is_uuid(id) || !ansekai::core::is_uuid(owner) || key.empty())
                {
                    continue;
                }

                all.games.push_back({id, key, owner, game.value("deleted", json(false)) == json(true), moment(game, "createdAt")});
                all.told[id] = {clean(game, "name", 100), moment(game, "createdAt")};

                const json &who = body["owners"].contains(owner) ? body["owners"][owner] : json(nullptr);

                if (who.is_object())
                {
                    all.owners[owner] = {owner, clean(who, "email", 254), clean(who, "displayName", 200), clean(who, "username", 64), clean(who, "plan", 64), clean(who, "status", 16),
                                         moment(who, "statusUntil"), clean(who, "statusReason", 500), who.contains("limit") && who["limit"].is_number_integer() ? std::optional(who["limit"].get<int64_t>()) : std::nullopt};
                }
            }

            std::string next = text(body, "next");

            if (next.empty())
            {
                return all;
            }

            // Every page but the last one is full, games one by one would take as long as the node likes
            if (next <= after || body["games"].size() < static_cast<std::size_t>(kPage))
            {
                return std::nullopt;
            }

            after = next;
        }

        return std::nullopt;
    }

    std::vector<Answer> ask_members(Database &database)
    {
        auto answers = papers::look_around(database);

        asked_at = Clock::now();

        return answers;
    }

    // The same, and then the other members again when it is time. A server that takes long with its answer would keep this main from hearing anybody: it gives out no
    // release then, and nobody hears that there are two of it
    std::optional<Holds> ask_holds(Database &database, const std::string &server)
    {
        auto held = holds_of(server);

        if (Clock::now() - asked_at >= papers::every())
        {
            static_cast<void>(ask_members(database));
        }

        return held;
    }

    // --- the parts

    json name_line(Database &database, const char *kind, const std::string &game, const std::string &server)
    {
        auto rows = database.query("SELECT g.name, COALESCE(NULLIF(u.email, ''), u.username, '') FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game});

        return {{"kind", kind}, {"id", game}, {"server", server}, {"name", rows.empty() ? "" : *rows.front()[0]}, {"email", rows.empty() ? "" : *rows.front()[1]}};
    }

    void hold_account(Database &database, const Owner &owner)
    {
        database.query("UPDATE users SET status = $2, status_until = to_timestamp(NULLIF($3::bigint, 0)), status_reason = $4, account_revision = account_revision + 1 WHERE id = $1",
                       {owner.id, owner.status, std::to_string(owner.status_until), owner.status_reason});
    }

    // An account that was made since the copy comes back as its server knows it, without a password and on Solo: whoever has the inbox makes a new password, and
    // Paddle says what it pays for. An email that is known here already wins
    bool bring_account(Database &database, const Owner &owner, const std::string &server, json &lines)
    {
        if (!database.query("SELECT 1 FROM users WHERE id = $1", {owner.id}).empty())
        {
            return true;
        }

        if (owner.email.find('@') == std::string::npos ||
            database.query("INSERT INTO users (id, email, display_name) SELECT $1, $2, $3 WHERE NOT EXISTS (SELECT 1 FROM users WHERE lower(email) = lower($2)) ON CONFLICT DO NOTHING RETURNING id",
                           {owner.id, owner.email, owner.display_name})
                .empty())
        {
            return false;
        }

        database.query("UPDATE users SET username = $2 WHERE id = $1 AND $2 <> '' AND NOT EXISTS (SELECT 1 FROM users WHERE username = $2)", {owner.id, owner.username});

        // A hold it got since stays one, nobody else tells of it
        if (owner.status == "banned" || owner.status == "suspended")
        {
            hold_account(database, owner);
        }

        lines.push_back({{"kind", "account"}, {"id", owner.id}, {"email", owner.email}, {"server", server}, {"plan", owner.plan}});

        return true;
    }

    void bring_game(Database &database, const std::string &id, const Holds &held, const std::string &server, json &lines)
    {
        const rules::Game &game = *std::ranges::find(held.games, id, &rules::Game::id);
        auto [name, created_at] = held.told.at(id);
        auto owner = held.owners.find(game.owner);
        Transaction transaction(database);

        if (owner == held.owners.end() || !bring_account(database, owner->second, server, lines))
        {
            lines.push_back({{"kind", "homeless"}, {"id", id}, {"server", server}, {"name", name}, {"email", owner == held.owners.end() ? "" : owner->second.email}});
            transaction.commit();
            return;
        }

        // Its owner may have another game of the same name by now
        name += database.query("SELECT 1 FROM games WHERE owner_id = $1 AND lower(name) = lower($2) AND deleted_at IS NULL", {owner->first, name}).empty() ? "" : " " + id.substr(0, 4);
        database.query("INSERT INTO games (id, owner_id, name, created_at, api_key, home, region, state) VALUES ($1, $2, $3, LEAST(now(), to_timestamp($4::bigint)), $5, $6, "
                       "(SELECT region FROM network_members WHERE name = $6), 'ready') ON CONFLICT DO NOTHING",
                       {id, owner->first, name, std::to_string(created_at), game.key, server});
        lines.push_back(name_line(database, "game", id, server));
        transaction.commit();
    }

    // Servers the others know and this main never let in. They joined after the copy was made, so nothing here could tell one of them from somebody who has the keys in an
    // older copy: they get none of the new keys by themselves
    void name_unknown(Database &database, const std::vector<Answer> &answers, json &lines)
    {
        std::set<std::string> unknown;

        // The ones gossip brought meanwhile have no secret here
        for (const auto &row : database.query("SELECT name FROM network_members WHERE role = 'node' AND secret = '' ORDER BY name LIMIT 200"))
        {
            unknown.insert(*row[0]);
        }

        for (const Answer &answer : answers)
        {
            const json members = answer.body.is_object() ? answer.body.value("members", json::array()) : json::array();

            for (const json &member : members.is_array() ? members : json::array())
            {
                std::string name = clean({{"name", member}}, "name", 253);

                if (!name.empty() && unknown.size() < kMostLines &&
                    database.query("SELECT 1 FROM network_members WHERE name = $1 UNION ALL SELECT 1 FROM network_removed WHERE name = $1", {name}).empty())
                {
                    unknown.insert(name);
                }
            }
        }

        for (const std::string &name : unknown)
        {
            lines.push_back({{"kind", "joined"}, {"server", name}});
        }
    }

    // Games that only their servers know. Written down once every server said what it holds: a game or a key that two of them claim is nobody's then
    void catch_up_games(Database &database, const std::map<std::string, Holds> &all, const std::vector<Answer> &answers, int64_t since)
    {
        std::map<std::string, rules::Known> here;
        std::map<std::string, std::vector<rules::Game>> there;
        json lines = json::array();

        for (const auto &row : database.query("SELECT id, api_key, home, deleted_at IS NOT NULL OR state <> 'ready' FROM games"))
        {
            here.emplace(*row[0], rules::Known{*row[1], *row[2], *row[3] == "t"});
        }

        name_unknown(database, answers, lines);

        for (const auto &[server, held] : all)
        {
            there[server] = held.games;
        }

        auto games = rules::compare_games(here, there, since);
        std::map<std::string, std::size_t> count;

        for (const auto &[id, server] : games.back)
        {
            count[server]++;
        }

        for (const auto &[server, many] : count)
        {
            if (many > kMostBack)
            {
                lines.push_back({{"kind", "many"}, {"server", server}, {"count", many}});
                std::erase_if(games.back, [&server](const auto &entry) { return entry.second == server; });
            }
        }

        for (const auto &[id, server] : games.back)
        {
            // One game that can't be written leaves the others their turn
            try
            {
                bring_game(database, id, all.at(server), server, lines);
            }
            catch (const ansekai::db::DatabaseError &error)
            {
                if (error.passes())
                {
                    throw;
                }

                std::cerr << "the game " << id << " of " << server << " couldn't be brought back: " << error.what() << std::endl;
                lines.push_back({{"kind", "homeless"}, {"id", id}, {"server", server}, {"name", ""}, {"email", ""}});
            }
        }

        for (const auto &id : games.twice)
        {
            lines.push_back({{"kind", "claimed"}, {"id", id}});
        }

        // An account that was closed before the copy was made may still have its games on their servers, and nobody brings either of them back
        for (const auto &[id, server] : games.before)
        {
            lines.push_back({{"kind", "gone"}, {"id", id}, {"server", server}, {"name", all.at(server).told.at(id).first}});
        }

        for (const auto &[id, server] : games.deleted)
        {
            lines.push_back(name_line(database, "deleted", id, server));
            database.query("UPDATE games SET deleted_at = now() WHERE id = $1 AND deleted_at IS NULL", {id});
        }

        for (const auto &[id, server] : games.missing)
        {
            lines.push_back(name_line(database, "missing", id, server));
        }

        if (lines.size() > kMostLines)
        {
            lines.erase(lines.begin() + kMostLines, lines.end());
        }

        set_part(database, "games", "", true, "", lines);

        // Players who ask here for such a game are sent to its server
        homes::load(database);
    }

    // What a server knows of an account in another way than this one. Of a hold and of a limit only the stricter side counts: the other way round nothing is lost
    // when the word of the main goes out. A plan that is paid comes from Paddle, only one that was given can be lost
    json differs(Database &database, const Owner &owner)
    {
        auto rows = database.query("SELECT CASE WHEN status_until <= now() THEN 'active' ELSE status END, plan, spend_rules::text, "
                                   "status <> 'active' AND (status_until IS NULL OR status_until >= COALESCE(to_timestamp(NULLIF($2::bigint, 0)), 'infinity')) FROM users WHERE id = $1",
                                   {owner.id, std::to_string(owner.status_until)});
        json theirs = json::object();

        if (rows.empty())
        {
            return theirs;
        }

        const auto &row = rows.front();

        if ((owner.status == "banned" || owner.status == "suspended") && (*row[3] != "t" || (owner.status == "banned" && *row[0] == "suspended")))
        {
            theirs["status"] = owner.status;
            theirs["statusUntil"] = owner.status_until;
            theirs["statusReason"] = owner.status_reason;
        }

        const json rules = ansekai::core::parse_json(*row[2]);
        bool card = rules.is_object() && rules.value("enforced", json(false)) == json(true) && !rules.contains("hard") && rules.contains("account");

        if (card && owner.limit && *owner.limit >= 0 && *owner.limit < rules["account"].get<int64_t>())
        {
            theirs["limit"] = *owner.limit;
        }

        auto plan = ansekai::auth::find_plan(*row[1]);

        if (!ansekai::billing::subscribed(database, owner.id) && !owner.plan.empty() && owner.plan != *row[1] && (!plan || owner.plan != plan->id))
        {
            theirs["plan"] = owner.plan;
        }

        return theirs;
    }

    // One server: accounts it knows in another way wait for the admin, all others hear the word of the main anew
    void catch_up_server(Database &database, const std::string &server, const Holds &held)
    {
        json lines = json::array();
        Transaction transaction(database);

        database.query("DELETE FROM office.apart WHERE server = $1", {server});

        for (const auto &[id, owner] : held.owners)
        {
            if (json theirs = differs(database, owner); !theirs.empty())
            {
                database.query("INSERT INTO office.apart (user_id, server, theirs) VALUES ($1, $2, $3::jsonb)", {id, server, theirs.dump(-1, ' ', false, json::error_handler_t::replace)});
            }
        }

        database.query("DELETE FROM account_deliveries WHERE home = $1", {server});
        set_part(database, "server", server, true, "", lines);
        transaction.commit();
    }

    void look_at_money(Database &database, int64_t since)
    {
        // A site that never sold anything has nobody to ask
        if (!ansekai::billing::paddle::has_keys("sandbox") && !ansekai::billing::paddle::has_keys("production"))
        {
            set_part(database, "events", "", true, "", json::array());
            set_part(database, "charges", "", true, "", json::array());
            return;
        }

        if (!ansekai::billing::enabled())
        {
            for (const char *part : {"events", "charges"})
            {
                if (waits(database, part))
                {
                    set_part(database, part, "", false, "payments_off", json::array());
                }
            }

            return;
        }

        // One that says no in the middle of it leaves the part waiting, with its words
        auto ask = [&](const char *part, auto look)
        {
            try
            {
                return look(database, since);
            }
            catch (const ansekai::db::DatabaseError &)
            {
                throw;
            }
            catch (const std::runtime_error &error)
            {
                std::cerr << "asking Paddle for the " << part << " since the copy stopped: " << error.what() << std::endl;

                return catch_up::Found{.done = false, .unclear = false, .problem = error.what(), .lines = json::array()};
            }
        };

        if (waits(database, "events"))
        {
            auto found = ask("events", catch_up::events);

            set_part(database, "events", "", found.done, found.problem, found.lines);

            if (found.unclear)
            {
                database.query("UPDATE office.parts SET problem = 'unclear' WHERE part = 'events' AND state = 'done'");
            }

            catch_up::read(database);
        }

        // The charges after the events: a customer who came since has a name here then
        if (!waits(database, "events") && waits(database, "charges"))
        {
            auto found = ask("charges", catch_up::charges);

            set_part(database, "charges", "", found.done, found.unclear && found.done ? "unclear" : found.problem, found.lines);
        }
    }

    // A node that came out of a copy: it hears every account again, and what was deleted since is stopped there again
    void welcome_back(Database &database, const std::string &server, int64_t copy_at)
    {
        if (!database.query("SELECT 1 FROM office.parts WHERE part = 'back' AND server = $1 AND copy_at = $2 AND state = 'done'", {server, std::to_string(copy_at)}).empty())
        {
            return;
        }

        database.query("INSERT INTO office.parts (part, server, copy_at) VALUES ('back', $1, $2) ON CONFLICT (part, server) DO UPDATE SET copy_at = EXCLUDED.copy_at, state = 'waiting', "
                       "problem = '', lines = '[]' WHERE office.parts.copy_at IS DISTINCT FROM EXCLUDED.copy_at",
                       {server, std::to_string(copy_at)});

        auto held = ask_holds(database, server);

        if (!held)
        {
            set_part(database, "back", server, false, "no_answer", json::array());
            return;
        }

        std::set<std::string> has;
        json lines = json::array();

        for (const auto &game : held->games)
        {
            has.insert(game.id);
        }

        for (const auto &row : database.query("SELECT id FROM games WHERE home = $1 AND state = 'ready' AND deleted_at IS NULL ORDER BY created_at", {server}))
        {
            if (!has.contains(*row[0]) && lines.size() < kMostLines)
            {
                lines.push_back(name_line(database, "missing", *row[0], server));
            }
        }

        Transaction transaction(database);

        database.query("DELETE FROM account_deliveries WHERE home = $1", {server});
        database.query("UPDATE games SET home_stopped = false WHERE home = $1 AND deleted_at IS NOT NULL AND purged_at IS NULL", {server});
        set_part(database, "back", server, true, "", lines);
        transaction.commit();
    }

    void catch_up_all(Database &database, const std::vector<Answer> &answers)
    {
        auto copy = database.query("SELECT copy_at FROM office.here").front()[0];
        int64_t since = (copy ? std::stoll(*copy) : 0) - kEarlier;

        if (waits(database, "events") || waits(database, "charges"))
        {
            look_at_money(database, since);
        }

        bool paddle_heard = !waits(database, "events") || !ansekai::billing::enabled();

        // Servers that are out by now or were never there have nothing to say
        database.query("DELETE FROM office.parts p WHERE p.part IN ('server', 'back') AND NOT EXISTS (SELECT 1 FROM network_members m WHERE m.name = p.server AND m.role = 'node')");
        database.query("DELETE FROM office.apart a WHERE NOT EXISTS (SELECT 1 FROM network_members m WHERE m.name = a.server) OR NOT EXISTS (SELECT 1 FROM users u WHERE u.id = a.user_id)");

        bool games = waits(database, "games");
        std::map<std::string, Holds> all;
        bool everybody = true;

        for (const auto &row : database.query("SELECT server, state FROM office.parts WHERE part = 'server' ORDER BY server"))
        {
            const std::string &server = *row[0];
            bool waiting = *row[1] == "waiting";
            auto answer = std::ranges::find(answers, server, &Answer::member);

            if (!waiting && !games)
            {
                continue;
            }

            if (answer == answers.end() || !answer->said.answered)
            {
                everybody = false;

                if (waiting)
                {
                    set_part(database, "server", server, false, "no_answer", json::array());
                }

                continue;
            }

            if (waiting)
            {
                ansekai::network::push_keys_to(database, server); // The ones in the copy are old, and this main made new ones
            }

            // A release of before this can't say what it holds
            if (answer->said.older)
            {
                set_part(database, "server", server, true, "", json::array({{{"kind", "older"}, {"server", server}}}));
                database.query("DELETE FROM account_deliveries WHERE home = $1", {server});
                continue;
            }

            auto held = ask_holds(database, server);

            if (!held)
            {
                everybody = false;

                if (waiting)
                {
                    set_part(database, "server", server, false, "no_answer", json::array());
                }

                continue;
            }

            // The word of the main on an account is good only once Paddle was heard. An answer that can't be written stops this server and none of the others
            try
            {
                if (waiting && paddle_heard)
                {
                    catch_up_server(database, server, *held);
                }
            }
            catch (const ansekai::db::DatabaseError &error)
            {
                if (error.passes())
                {
                    throw;
                }

                std::cerr << "what " << server << " holds couldn't be compared: " << error.what() << std::endl;
                set_part(database, "server", server, false, "failed", json::array());
            }

            all.emplace(server, std::move(*held));
        }

        if (games && everybody)
        {
            catch_up_games(database, all, answers, since);
        }
        else if (games)
        {
            set_part(database, "games", "", false, "no_answer", json::array());
        }

        // Every payment is written down, and every server said whether somebody lowered a limit since: charges go out again
        if (catch_up::held() && database.query("SELECT 1 FROM office.parts WHERE (part IN ('events', 'charges') AND (state = 'waiting' OR problem <> '')) "
                                               "OR (part = 'server' AND state = 'waiting')")
                                    .empty())
        {
            catch_up::let_go(database);
        }
    }

    // The mails of before the start go out once somebody said that this is the main, until then they are put off again and again
    void put_off_mails(Database &database)
    {
        bool may = papers::may_send();

        for (const char *waiting : {"mail_outbox SET next_at = now() + $2::int * interval '5 minutes' WHERE sent_at IS NULL", "game_mails SET next_at = now() + $2::int * interval '5 minutes' WHERE state = 'waiting'"})
        {
            database.query("UPDATE " + std::string(waiting) + " AND created_at <= $1::timestamptz", {started_at, may ? "0" : "1"});
        }

        mails_rest = !may;
    }

    void step(Database &database, const std::vector<Answer> &answers)
    {
        if (mails_rest)
        {
            put_off_mails(database);
        }

        for (const Answer &answer : answers)
        {
            if (auto back = answer.body.is_object() ? answer.body.value("cameBack", json(nullptr)) : json(nullptr); back.is_number_integer())
            {
                welcome_back(database, answer.member, back.get<int64_t>());
            }
        }

        if (busy)
        {
            catch_up_all(database, answers);
        }

        refresh_busy(database);
    }

    // --- the page

    Response admin_office(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        json parts = json::array();
        json apart = json::array();
        json unaware = json::array();
        json said = papers::said(database);
        auto here = database.query("SELECT charges_held, copy_at FROM office.here").front();

        for (const auto &row : database.query("SELECT part, server, state, problem, lines::text, copy_at, extract(epoch FROM changed_at)::bigint FROM office.parts "
                                              "ORDER BY array_position(ARRAY['start', 'events', 'charges', 'games', 'server', 'back'], part), server"))
        {
            parts.push_back({{"part", *row[0]}, {"server", *row[1]}, {"done", *row[2] == "done"}, {"problem", *row[3]}, {"lines", json::parse(*row[4])},
                             {"copyAt", row[5] ? json(std::stoll(*row[5])) : json(nullptr)}, {"at", std::stoll(*row[6])}});
        }

        for (const auto &row : database.query("SELECT a.user_id, a.server, a.theirs::text, COALESCE(NULLIF(u.email, ''), u.username, ''), u.status, u.plan FROM office.apart a "
                                              "JOIN users u ON u.id = a.user_id ORDER BY 4, 2"))
        {
            apart.push_back({{"id", *row[0]}, {"server", *row[1]}, {"theirs", json::parse(*row[2])}, {"email", *row[3]}, {"status", *row[4]}, {"plan", *row[5]}});
        }

        // They can't tell this main from the one before it, and they obey both
        if (said["paper"].is_object())
        {
            for (const auto &row : database.query("SELECT m.name FROM network_members m WHERE m.role = 'node' AND m.secret <> '' AND NOT EXISTS (SELECT 1 FROM office.told t WHERE t.name = m.name AND t.number = $1) ORDER BY m.name",
                                                  {std::to_string(said["number"].get<int64_t>())}))
            {
                unaware.push_back(*row[0]);
            }
        }

        return {.body = json{{"number", said["number"]},
                             {"madeAt", said["paper"].is_object() ? said["paper"]["madeAt"] : json(nullptr)},
                             {"copyAt", here[1] ? json(std::stoll(*here[1])) : json(nullptr)},
                             {"held", *here[0] == "t"},
                             {"parts", parts},
                             {"apart", apart},
                             {"unaware", unaware}}
                            .dump()};
    }

    // Two servers know an account in two ways, the admin says which one is right. A plan that was given is given again on the page of the accounts
    std::vector<std::string> settle_apart(Database &database, const std::string &user, const std::string &server, bool theirs)
    {
        Transaction transaction(database);
        std::vector<std::string> settled;

        for (const auto &row : database.query("DELETE FROM office.apart WHERE CASE WHEN $1 <> '' THEN user_id = $2 ELSE server = $3 END RETURNING user_id, theirs::text", {user, ansekai::db::id(user), server}))
        {
            const json told = json::parse(*row[1]);

            if (theirs && told.contains("status"))
            {
                hold_account(database, {.id = *row[0], .email = "", .display_name = "", .username = "", .plan = "", .status = text(told, "status"), .status_until = moment(told, "statusUntil"),
                                        .status_reason = text(told, "statusReason"), .limit = {}});
            }

            if (theirs && told.contains("limit"))
            {
                database.query("UPDATE users SET overage_limit_cents = LEAST(overage_limit_cents, $2::bigint) WHERE id = $1", {*row[0], std::to_string(told["limit"].get<int64_t>())});
            }

            settled.push_back(*row[0]);
        }

        transaction.commit();

        return settled;
    }

    Response admin_change(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string action = text(body, "action");
        std::string id = text(body, "id");
        auto &database = ansekai::db::thread_connection();

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (action == "again")
        {
            ansekai::office::round::again(database);
        }
        else if (action == "charge")
        {
            // Not before Paddle was asked at all: then nobody could have looked at anything
            if (waits(database, "events") || waits(database, "charges"))
            {
                return error_response(409, "still_waiting");
            }

            catch_up::let_go(database);
            database.query("UPDATE office.parts SET problem = '' WHERE part IN ('events', 'charges')");
        }
        else if (action == "send")
        {
            if (!ansekai::office::round::account_of_charge(database, id) || !catch_up::send_again(database, std::stoll(id)))
            {
                return error_response(404, "charge_not_found");
            }

            database.query("UPDATE office.parts SET lines = COALESCE((SELECT jsonb_agg(l) FROM jsonb_array_elements(lines) l WHERE NOT (l ->> 'kind' = 'left' AND l ->> 'id' = $1)), '[]') WHERE part = 'charges'", {id});
        }
        else if (action == "ours" || action == "theirs")
        {
            // One account, or every one a server knows in another way: a server in wrong hands may hold everybody
            auto settled = settle_apart(database, id, text(body, "server"), action == "theirs");

            if (settled.empty())
            {
                return error_response(404, "account_not_found");
            }

            for (const std::string &user : settled)
            {
                ansekai::billing::refresh_limits(database, user);
            }
        }
        else if (action == "close")
        {
            if (busy || catch_up::held())
            {
                return error_response(409, "still_waiting");
            }

            // What a node came back with stays known, or the next question would find it new
            database.query("DELETE FROM office.parts WHERE part <> 'back'");
            database.query("UPDATE office.parts SET lines = '[]'");
        }
        else
        {
            return error_response(400, "invalid_action");
        }

        refresh_busy(database);
        wake_up();

        return {.body = "{}"};
    }
} // namespace

/**
 * Before a port opens
 */
void ansekai::office::round::begin(Database &database)
{
    if (ansekai::site::settings()->role == "main" && papers::older_database(database))
    {
        // Until when it knew of money, everything after it has to be asked for
        int64_t since = std::stoll(*database.query("SELECT extract(epoch FROM COALESCE(GREATEST((SELECT max(received_at) FROM billing_events), (SELECT max(updated_at) FROM overage_charges)), "
                                                   "now() - interval '30 days'))::bigint")
                                        .front()[0]);
        Transaction transaction(database);

        catch_up_since(database, since);
        database.query("INSERT INTO office.parts (part, state, lines) VALUES ('start', 'done', '[{\"kind\": \"older_database\"}]') ON CONFLICT (part, server) DO UPDATE SET lines = EXCLUDED.lines, changed_at = now()");
        papers::take_money(database);
        transaction.commit();
        std::cerr << "the database is older than what this server did with money: nothing is charged until Paddle was asked what came since" << std::endl;
    }

    papers::note_start(database);
    papers::keep_money();
    refresh_busy(database);
    started_at = *database.query("SELECT clock_timestamp()::text").front()[0];

    if (!papers::may_send())
    {
        put_off_mails(database);
    }
}

void ansekai::office::round::run(std::stop_token stop)
{
    while (!stop.stop_requested())
    {
        try
        {
            auto &database = ansekai::db::thread_connection();
            auto settings = ansekai::site::settings();

            if (settings->setup_done && settings->role == "main" && !settings->network_id.empty())
            {
                step(database, ask_members(database));
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "catching up failed: " << error.what() << std::endl;
        }

        std::unique_lock lock(wake_mutex);

        wake.wait_for(lock, stop, papers::every(), [] { return wanted; });
        wanted = false;
    }
}

bool ansekai::office::round::may_tell(Database &database, const std::string &user_id, const std::string &server)
{
    return !busy || database.query("SELECT 1 FROM office.parts WHERE part = 'server' AND server = $1 AND state = 'waiting' UNION ALL SELECT 1 FROM office.apart WHERE user_id = $2", {server, user_id}).empty();
}

/**
 * After a copy
 */
int64_t ansekai::office::round::renew_numbers(Database &database, bool drop_mails)
{
    for (const auto &row : database.query("SELECT format('%I.%I', schemaname, sequencename), COALESCE(last_value, start_value) + $1::bigint FROM pg_sequences "
                                          "WHERE schemaname = 'public' AND COALESCE(last_value, start_value) + $1::bigint < max_value",
                                          {std::to_string(kStep)}))
    {
        database.query("SELECT setval($1::regclass, $2::bigint)", {*row[0], *row[1]});
    }

    if (!drop_mails)
    {
        return 0;
    }

    // Most of them went out in the minutes after the copy, and a code of then opens nothing now. Nobody knows which ones did: so they are unsure and not failed, and code
    // that names its mails doesn't send one of them a second time
    auto rows = database.query("WITH site AS (DELETE FROM mail_outbox WHERE sent_at IS NULL RETURNING 1), games AS (UPDATE game_mails SET state = 'unsure', stage = 'late', done_at = now(), "
                               "to_address = NULL, ticket_hash = NULL, params = NULL WHERE state = 'waiting' RETURNING 1) SELECT (SELECT count(*) FROM site) + (SELECT count(*) FROM games)");

    return std::stoll(*rows.front()[0]);
}

int64_t ansekai::office::round::catch_up_since(Database &database, int64_t copy_at)
{
    int64_t mails = renew_numbers(database, true);

    database.query("UPDATE office.here SET charges_held = true, copy_at = $1", {std::to_string(copy_at)});
    database.query("DELETE FROM office.apart");
    database.query("DELETE FROM office.parts WHERE part <> 'start'");
    database.query("INSERT INTO office.parts (part) VALUES ('events'), ('charges'), ('games')");
    database.query("INSERT INTO office.parts (part, server) SELECT 'server', name FROM network_members WHERE role = 'node' AND secret <> ''");

    return mails;
}

void ansekai::office::round::again(Database &database)
{
    Transaction transaction(database);

    // Charges rest from here on: what is looked up again may be a payment nobody wrote down
    if (!database.query("UPDATE office.here SET charges_held = true WHERE copy_at IS NOT NULL RETURNING 1").empty())
    {
        database.query("UPDATE office.parts SET state = 'waiting', problem = '' WHERE part <> 'start'");
        database.query("INSERT INTO office.parts (part) VALUES ('events'), ('charges'), ('games') ON CONFLICT DO NOTHING");
        database.query("INSERT INTO office.parts (part, server) SELECT 'server', name FROM network_members WHERE role = 'node' AND secret <> '' ON CONFLICT DO NOTHING");
    }

    transaction.commit();
}

std::optional<std::string> ansekai::office::round::account_of_charge(Database &database, const std::string &charge)
{
    int64_t id = 0;
    auto end = charge.data() + charge.size();

    if (charge.empty() || std::from_chars(charge.data(), end, id).ptr != end)
    {
        return std::nullopt;
    }

    auto rows = database.query("SELECT COALESCE(NULLIF(u.email, ''), u.username, '') FROM overage_charges c JOIN users u ON u.id = c.user_id WHERE c.id = $1 AND c.status = 'unsure' AND c.office <> $2",
                               {std::to_string(id), std::to_string(ansekai::office::number(database))});

    return rows.empty() ? std::nullopt : std::optional(*rows.front()[0]);
}

/**
 * Add the routes
 */
void ansekai::office::round::add_routes(http::Router &router)
{
    router.add("POST", kHoldsRoute, holds, RouteMode::Blocking);
    router.add("GET", "/api/admin/network/office", admin_office, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/office", admin_change, RouteMode::Blocking);
}
