#include "ansekai/site/alerts.hpp"

#include "ansekai/auth/routes.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/text.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/server.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <vector>

/**
 * Usings
 */
using ansekai::core::start_of;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::seconds kSendEvery(5);
constexpr std::chrono::minutes kRemindEvery(30); // A problem that holds is told again this often
constexpr std::chrono::minutes kSendAgain(1);    // A message no channel took goes again after this
constexpr int kNoticeTries = 12;                 // Rounds a notice waits for a channel before the ones behind it go on
constexpr double kDiskFull = 0.85;
constexpr int64_t kSecurityWaits = 7 * 24 * 3600; // A security update of the system that waited this long for a release is a problem
constexpr double kDiskBroken = 0.95; // The health of the server fails above this
constexpr int64_t kBackupOld = 50 * 3600; // The backup runs every night, two nights without a good one are a problem
constexpr int64_t kCopiesOld = 6 * 3600;  // ansekai-copies runs every hour, a long download may take a few of them
constexpr int kCopiesNamed = 3;           // Servers one message about copies names
constexpr uint64_t kFailedRequests = 10;  // 5xx in half a minute that make a problem, when they are 5 % of the requests or more
constexpr uint64_t kSlowRequests = 15;    // Requests over a second in half a minute
constexpr long kSendSeconds = 10;
constexpr long kProblemsOfMember = 20;       // Open problems of one node,
constexpr std::size_t kNoticesOfMember = 20; // and its notices and its new problems in an hour, each

namespace
{
    // A problem or a happening on its way to the main, or to the admins on the main
    struct Event
    {
        std::string action; // raise, clear or tell
        std::string key;
        std::string title;
        std::string detail;
    };

    // A problem the main knows of now
    struct Active
    {
        std::string title;
        std::string detail;
        Clock::time_point told_at{}; // The last try, also one that failed
        bool told = false;
        bool failed = false; // No channel took the last message about it
        bool over = false;
    };

    std::mutex mutex;
    std::deque<Event> events;
    std::map<std::string, std::string> raised; // Keys of this server that hold now, with their words, so the same problem goes once
    std::map<std::string, Active> active;     // On the main: every problem of the network
    std::string telegram_api = "https://api.telegram.org";
    std::chrono::seconds check_every(30); // The tests look every few seconds
    std::vector<std::filesystem::path> folders;
    std::filesystem::path marker;
    std::filesystem::path os_updates; // What ansekai-os-check counted: the security updates that wait and since when
    std::filesystem::path backup;     // How the last backup of the database ended, ansekai-backup writes it
    std::filesystem::path copies;     // How the copies of other servers stand that this one keeps, ansekai-copies writes it

    std::string server_name()
    {
        auto settings = ansekai::site::settings();

        return settings->node_name.empty() ? "this server" : settings->node_name;
    }

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);

        return size * count;
    }

    // A JSON body to a URL, true when it answered 2xx
    bool post_json(const std::string &url, const json &body)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string text = body.dump(-1, ' ', false, json::error_handler_t::replace);
        std::string answer;
        long status = 0;
        curl_slist *list = curl_slist_append(nullptr, "Content-Type: application/json");
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, text.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(text.size()));
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kSendSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &answer);

        if (curl_easy_perform(curl.get()) != CURLE_OK)
        {
            return false;
        }

        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);

        return status / 100 == 2;
    }

    json channels()
    {
        json read = ansekai::core::parse_json(ansekai::site::settings()->alerts);

        return read.is_object() ? read : json::object();
    }

    // One message to every channel the admin set, what each of them answered comes back
    json send(const std::string &state, const std::string &title, const std::string &detail)
    {
        json set = channels();
        json sent = json::object();
        std::string site = ansekai::site::settings()->node_name;
        std::string text = state + ": " + title + (detail.empty() ? "" : "\n" + detail) + (site.empty() ? "" : "\n" + site);

        // Mails wait in PostgreSQL, a database that is away keeps them back but not Telegram and Discord
        if (set.value("email", true))
        {
            try
            {
                auto &database = ansekai::db::thread_connection();
                auto admins = database.query("SELECT id FROM users WHERE is_admin AND email IS NOT NULL AND email <> ''");

                for (const auto &row : admins)
                {
                    ansekai::mail::send_to_user(database, *row[0], ansekai::mail::templates::kAlert, {{"state", state}, {"title", title}, {"detail", detail}});
                }

                sent["email"] = !admins.empty();
            }
            catch (const std::exception &error)
            {
                std::cerr << "the mail of an alert failed: " << error.what() << std::endl;
                sent["email"] = false;
            }
        }

        if (std::string token = set.value("telegramToken", ""); !token.empty() && !set.value("telegramChat", "").empty())
        {
            sent["telegram"] = post_json(telegram_api + "/bot" + token + "/sendMessage", {{"chat_id", set.value("telegramChat", "")}, {"text", text}});
        }

        if (std::string webhook = set.value("discordWebhook", ""); !webhook.empty())
        {
            sent["discord"] = post_json(webhook, {{"content", text}});
        }

        return sent;
    }

    // Whether a message reached somebody, or there is no channel it could go to
    bool reached(const json &sent)
    {
        return sent.empty() || std::ranges::any_of(sent, [](const json &took) { return took == true; });
    }

    // What the main does with a problem, of its own or of a node, false when no channel took a notice
    bool take(const Event &event)
    {
        if (event.action == "tell")
        {
            return reached(send("Notice", event.title, event.detail));
        }

        std::scoped_lock lock(mutex);

        if (event.action == "raise")
        {
            auto &problem = active[event.key];

            problem.title = event.title;
            problem.detail = event.detail;
            problem.over = false;
        }
        else if (auto found = active.find(event.key); found != active.end())
        {
            found->second.over = true;
        }

        return true;
    }

    void queue(Event event)
    {
        std::scoped_lock lock(mutex);

        if (events.size() < 1000)
        {
            events.push_back(std::move(event));
        }
    }

    // The first event of the line was told, only the thread of the alerts takes one away
    void told()
    {
        std::scoped_lock lock(mutex);

        events.pop_front();
    }

    // The name of the main as the database told it last: a node whose database is away still knows whom to tell of that
    std::string main_name()
    {
        static std::string known; // Only the thread of the alerts comes here

        try
        {
            auto rows = ansekai::db::thread_connection().query("SELECT name FROM network_members WHERE role = 'main' LIMIT 1", {}, std::chrono::seconds(2));
            known = rows.empty() ? "" : *rows.front()[0];
        }
        catch (const ansekai::db::DatabaseError &)
        {
        }

        return known;
    }

    // Events of this server leave: to the admins on the main, to the main on a node; one the main didn't take waits for the next round
    void deliver()
    {
        bool main = ansekai::site::settings()->role != "node";
        std::string home = main ? "" : main_name();

        while (true)
        {
            Event event;

            {
                std::scoped_lock lock(mutex);

                if (events.empty())
                {
                    return;
                }

                // A copy: it leaves the line once it was told, whatever goes wrong on the way
                event = events.front();
            }

            if (main)
            {
                static int tries = 0;

                if (!take(event) && ++tries < kNoticeTries)
                {
                    return;
                }

                tries = 0;
                told();
                continue;
            }

            auto answer = home.empty() ? std::expected<json, ansekai::rooms::network::Failure>(std::unexpected(ansekai::rooms::network::Failure{}))
                                       : ansekai::rooms::network::call(home, "/api/network/alert",
                                                                       {{"action", event.action}, {"key", event.key}, {"title", event.title}, {"detail", event.detail}},
                                                                       std::chrono::seconds(5));

            // The main has enough of this server for now, it keeps nothing back for that
            if (!answer && answer.error().status != 429)
            {
                return;
            }

            told();
        }
    }

    // On the main: a problem is told when it starts and every half hour while it holds, the end of a told one once
    void remind()
    {
        struct Message
        {
            std::string key;
            std::string state;
            std::string title;
            std::string detail;
            bool over;
        };

        std::vector<Message> messages;

        {
            std::scoped_lock lock(mutex);

            for (auto problem = active.begin(); problem != active.end();)
            {
                Active &about = problem->second;
                auto since = Clock::now() - about.told_at;

                if (about.over && !about.told)
                {
                    problem = active.erase(problem);
                    continue;
                }

                if (about.failed ? since >= kSendAgain : about.over || !about.told || since >= kRemindEvery)
                {
                    messages.push_back({problem->first, about.over ? "Resolved" : about.told ? "Still a problem" : "Problem", about.title, about.over ? "" : about.detail, about.over});
                }

                ++problem;
            }
        }

        for (const Message &message : messages)
        {
            bool took = reached(send(message.state, message.title, message.detail));
            std::scoped_lock lock(mutex);
            auto found = active.find(message.key);

            if (found == active.end())
            {
                continue;
            }

            Active &about = found->second;

            if (took && message.over && about.over)
            {
                active.erase(found);
                continue;
            }

            // A problem that came back while its end was told is a new one
            about.told = took ? !message.over : about.told;
            about.failed = !took;
            about.told_at = Clock::now();
        }
    }

    // The share of a disk in use, 0 when it can't be read
    double used_of(const std::filesystem::path &folder)
    {
        std::error_code error;
        auto space = std::filesystem::space(folder, error);

        return error || space.capacity == 0 ? 0 : 1.0 - static_cast<double>(space.available) / static_cast<double>(space.capacity);
    }

    bool database_answers()
    {
        try
        {
            // Quicker than the timeout of other queries, systemd asks /api/health and waits only so long
            ansekai::db::thread_connection().query("SELECT 1", {}, std::chrono::seconds(2));
            return true;
        }
        catch (const std::exception &)
        {
            return false;
        }
    }

    // A backup that failed is only seen on the day it is needed, so it is told, and so is one nobody can tell how it ended. A server that never made one
    // has no file and nothing to tell
    void check_backup(const std::string &self, int64_t now)
    {
        std::ifstream file(backup);

        if (!file)
        {
            return;
        }

        json last = json::parse(file, nullptr, false);

        if (!last.is_object() || !last.contains("ok") || !last["ok"].is_boolean() || !last.contains("good") || !last["good"].is_number_integer())
        {
            ansekai::site::alerts::raise("backup", "How the last backup of the database on " + self + " ended can't be read",
                                         backup.string() + " isn't what ansekai-backup writes, see journalctl -u ansekai-backup");
            return;
        }

        bool ok = last["ok"].get<bool>();
        int64_t good = last["good"].get<int64_t>();
        std::string message = last.contains("message") && last["message"].is_string() ? start_of(last["message"].get<std::string>(), 300) : "";
        int64_t age = std::abs(now - good); // A clock that jumped back makes the last good one lie ahead

        if (!ok)
        {
            ansekai::site::alerts::raise("backup", "The backup of the database failed on " + self,
                                         (message.empty() ? "" : message + ". ") + (good > 0 ? "The last good one is " + std::to_string(age / 86400) + " days old" : "There is no good one yet") +
                                             ", see journalctl -u ansekai-backup");
        }
        else if (good > 0 && age >= kBackupOld)
        {
            ansekai::site::alerts::raise("backup", "The database of " + self + " has no new backup", "The last one is " + std::to_string(age / 86400) + " days old, see systemctl status ansekai-backup.timer");
        }
        else
        {
            ansekai::site::alerts::clear("backup");
        }

        // The backup on this disk is good, but none of it left the machine. A server without a backup key makes no locked copy and says nothing of one
        std::string copy = last.contains("copy") && last["copy"].is_string() ? start_of(last["copy"].get<std::string>(), 300) : "";

        if (!copy.empty())
        {
            ansekai::site::alerts::raise("copy", "The locked copy of " + self + " for other servers failed", copy + ", see journalctl -u ansekai-backup");
        }
        else
        {
            ansekai::site::alerts::clear("copy");
        }
    }

    // The locked copies of other servers this one keeps: what is wrong with one is told here, and by the silence at the outside address root may have set.
    // A server that keeps none has no file
    void check_copies(const std::string &self, int64_t now)
    {
        std::ifstream file(copies);

        if (!file)
        {
            ansekai::site::alerts::clear("copies");
            return;
        }

        json last = json::parse(file, nullptr, false);

        if (!last.is_object() || !last.contains("at") || !last["at"].is_number_integer() || !last.contains("servers") || !last["servers"].is_array())
        {
            ansekai::site::alerts::raise("copies", "How the copies that " + self + " keeps stand can't be read", copies.string() + " isn't what ansekai-copies writes, see journalctl -u ansekai-copies");
            return;
        }

        if (std::abs(now - last["at"].get<int64_t>()) >= kCopiesOld)
        {
            ansekai::site::alerts::raise("copies", self + " doesn't look for new copies of other servers", "It asks every hour, see systemctl status ansekai-copies.timer");
            return;
        }

        std::string names;
        std::string details;
        int wrong = 0;

        for (const auto &server : last["servers"])
        {
            auto text = [&server](const char *name) { return server.is_object() && server.contains(name) && server[name].is_string() ? server[name].get<std::string>() : std::string(); };
            std::string problem = text("problem");

            // The first few by their names, one message has to hold them
            if (!problem.empty() && ++wrong <= kCopiesNamed)
            {
                std::string name = start_of(text("server"), 100);
                names += (names.empty() ? "" : ", ") + name;
                details += (details.empty() ? "" : ". ") + name + ": " + start_of(problem, 200);
            }
        }

        if (wrong > 0)
        {
            ansekai::site::alerts::raise("copies", "The copies of " + names + (wrong > kCopiesNamed ? " and " + std::to_string(wrong - kCopiesNamed) + " more" : "") + " on " + self + " need a look",
                                         details + ". See journalctl -u ansekai-copies on " + self);
        }
        else
        {
            ansekai::site::alerts::clear("copies");
        }
    }

    // What this server looks at itself; the main also looks at the members gossip knows
    void check(int &scylla_misses)
    {
        std::string self = server_name();

        for (const auto &folder : folders)
        {
            double used = used_of(folder);
            std::string key = "disk " + folder.string();

            if (used >= kDiskFull)
            {
                ansekai::site::alerts::raise(key, "The disk of " + self + " is " + std::to_string(static_cast<int>(used * 100)) + " % full",
                                             folder.string() + " holds files, saves and the cache, a full disk stops writes");
            }
            else
            {
                ansekai::site::alerts::clear(key);
            }
        }

        // Updates of the system go in with releases, a server that gets none keeps its holes
        std::ifstream counted(os_updates);
        json waiting = counted ? json::parse(counted, nullptr, false) : json({{"security", 0}, {"since", 0}});
        auto whole = [&waiting](const char *name) { return waiting.is_object() && waiting.contains(name) && waiting[name].is_number_integer(); };
        bool readable = whole("security") && whole("since");
        int64_t security = readable ? waiting["security"].get<int64_t>() : 0;
        int64_t since = readable ? waiting["since"].get<int64_t>() : 0;
        int64_t now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

        if (!readable)
        {
            ansekai::site::alerts::raise("security updates", "The security updates that wait on " + self + " can't be counted",
                                         os_updates.string() + " isn't what ansekai-os-check writes, see journalctl -u ansekai-os-check");
        }
        else if (security > 0 && since > 0 && now - since >= kSecurityWaits)
        {
            ansekai::site::alerts::raise("security updates", std::to_string(security) + " security updates wait on " + self,
                                         "The oldest waits " + std::to_string((now - since) / 86400) + " days, a release installs them: install.sh --release and ship.sh");
        }
        else
        {
            ansekai::site::alerts::clear("security updates");
        }

        check_backup(self, now);
        check_copies(self, now);

        if (database_answers())
        {
            ansekai::site::alerts::clear("database");
        }
        else
        {
            ansekai::site::alerts::raise("database", "PostgreSQL doesn't answer " + self, "Every request that reads or writes fails until it answers again");
        }

        // ScyllaDB of a network: a miss can be a moment, two in a row are a problem
        // Asked here too, a server that stopped writing to it while it was away would never see it come back
        bool scylla_answers = !ansekai::scylla::enabled() || ansekai::scylla::probe();
        scylla_misses = scylla_answers ? 0 : scylla_misses + 1;

        if (scylla_misses >= 2)
        {
            ansekai::site::alerts::raise("scylla", "ScyllaDB doesn't answer " + self, "Usage and logs of the network wait, the limits of accounts are guessed");
        }
        else if (scylla_misses == 0)
        {
            ansekai::site::alerts::clear("scylla");
        }

        auto counts = ansekai::http::take_counts();

        if (counts.failed >= kFailedRequests && counts.failed * 20 >= counts.requests)
        {
            ansekai::site::alerts::raise("errors", self + " answers with errors",
                                         std::to_string(counts.failed) + " of " + std::to_string(counts.requests) + " requests failed in half a minute, see journalctl -u ansekai-backend");
        }
        else if (counts.failed == 0 || counts.failed * 20 < counts.requests)
        {
            ansekai::site::alerts::clear("errors");
        }

        if (counts.slow >= kSlowRequests)
        {
            ansekai::site::alerts::raise("slow", self + " is slow", std::to_string(counts.slow) + " requests took over a second in half a minute");
        }
        else
        {
            ansekai::site::alerts::clear("slow");
        }

        if (ansekai::site::settings()->role == "node")
        {
            return;
        }

        // A member gossip calls dead for two looks is down, it comes back when gossip hears it again. A few seconds of lost packets on a long road
        // make a member dead and alive again, that is in the log of gossip and tells nobody
        static std::map<std::string, Clock::time_point> dead_since;

        for (const auto &[name, health] : ansekai::network::gossip::health())
        {
            std::string key = "member " + name;

            if (health.status == "dead")
            {
                auto since = dead_since.try_emplace(name, Clock::now()).first->second;

                // Dead at two looks in a row, a minute here and a few seconds in the tests
                if (Clock::now() - since >= 2 * check_every)
                {
                    ansekai::site::alerts::raise(key, "The server " + name + " is down", "It stopped answering the other servers for a minute, its games and rooms can't be reached");
                }
            }
            else
            {
                dead_since.erase(name);

                if (health.status == "alive")
                {
                    ansekai::site::alerts::clear(key);
                }
            }
        }
    }

    Response health(const Request &)
    {
        std::vector<std::string> failing;

        if (!database_answers())
        {
            failing.emplace_back("database");
        }

        if (ansekai::scylla::enabled() && !ansekai::scylla::connected())
        {
            failing.emplace_back("scylla");
        }

        for (const auto &folder : folders)
        {
            if (used_of(folder) >= kDiskBroken)
            {
                failing.emplace_back("disk");
                break;
            }
        }

        if (failing.empty())
        {
            return {.body = json{{"status", "ok"}}.dump()};
        }

        return {.status = 503, .body = json{{"status", "failing"}, {"failing", failing}}.dump()};
    }

    // What the admin side shows: the channels without their secrets, and the problems that hold now
    json admin_view()
    {
        json set = channels();
        json problems = json::array();

        {
            std::scoped_lock lock(mutex);

            for (const auto &[key, problem] : active)
            {
                if (!problem.over)
                {
                    problems.push_back({{"title", problem.title}, {"detail", problem.detail}});
                }
            }
        }

        return {{"email", set.value("email", true)},
                {"telegram", !set.value("telegramToken", "").empty()},
                {"telegramChat", set.value("telegramChat", "")},
                {"discord", !set.value("discordWebhook", "").empty()},
                {"problems", problems}};
    }

    Response admin_get(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        return {.body = admin_view().dump()};
    }

    // A Discord webhook is https on Discord, a test server on this machine may use http
    bool good_webhook(const std::string &url)
    {
        static const std::regex discord(R"(^https://(discord\.com|discordapp\.com|ptb\.discord\.com|canary\.discord\.com)/api/webhooks/\d+/[A-Za-z0-9_\-]+$)");
        static const std::regex local(R"(^http://(127\.0\.0\.1|localhost)(:\d+)?/.*$)");

        return std::regex_match(url, discord) || std::regex_match(url, local);
    }

    // Fields that come set them, a token or a webhook left out stays as it was, an empty one is taken away
    Response admin_set(const Request &request)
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

        json set = channels();
        static const std::regex token(R"(^\d{5,15}:[A-Za-z0-9_\-]{30,60}$)");
        static const std::regex chat(R"(^-?\d{1,20}$|^@[A-Za-z0-9_]{5,32}$)");

        if (body.contains("email"))
        {
            set["email"] = body["email"].is_boolean() && body["email"].get<bool>();
        }

        auto field = [&body](const char *name) { return body.contains(name) && body[name].is_string() ? std::optional(body[name].get<std::string>()) : std::nullopt; };

        if (auto value = field("telegramToken"))
        {
            if (!value->empty() && !std::regex_match(*value, token))
            {
                return error_response(400, "invalid_telegram_token");
            }

            set["telegramToken"] = *value;
        }

        if (auto value = field("telegramChat"))
        {
            if (!value->empty() && !std::regex_match(*value, chat))
            {
                return error_response(400, "invalid_telegram_chat");
            }

            set["telegramChat"] = *value;
        }

        if (auto value = field("discordWebhook"))
        {
            if (!value->empty() && !good_webhook(*value))
            {
                return error_response(400, "invalid_discord_webhook");
            }

            set["discordWebhook"] = *value;
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET alerts = $1::jsonb", {ansekai::site::secrets::seal_alerts(set.dump())});
        ansekai::site::load(database);

        return {.body = admin_view().dump()};
    }

    // A test goes to every channel at once, the answer says which one took it
    Response admin_test(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        return {.body = json{{"sent", send("Test", "Alerts of Ansekai reach you here", "This is a test from the admin side")}}.dump()};
    }

    // Alerts of one member, one that goes wrong doesn't bury the ones of the others: so many open problems, and so many notices in an hour
    bool may_alert(const std::string &member, const std::string &action, const std::string &key)
    {
        static std::map<std::string, std::deque<Clock::time_point>> told_by;

        std::scoped_lock lock(mutex);

        if (action != "tell" && action != "raise")
        {
            return true;
        }

        if (action == "raise" && active.contains(key))
        {
            return true;
        }

        if (action == "raise" && std::ranges::count_if(active, [&](const auto &problem) { return problem.first.starts_with(member + " "); }) >= kProblemsOfMember)
        {
            return false;
        }

        // A problem that comes and goes is a message each time, so new ones are counted like notices
        auto &told = told_by[member + " " + action];

        while (!told.empty() && Clock::now() - told.front() > std::chrono::hours(1))
        {
            told.pop_front();
        }

        if (told.size() >= kNoticesOfMember)
        {
            return false;
        }

        told.push_back(Clock::now());

        return true;
    }

    // A node tells the main of a problem of its own
    Response from_member(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object() || ansekai::site::settings()->role == "node")
        {
            return error_response(404, "not_found");
        }

        auto text = [&body](const char *name) { return body.contains(name) && body[name].is_string() ? body[name].get<std::string>() : std::string(); };
        std::string action = text("action");

        if (action != "raise" && action != "clear" && action != "tell")
        {
            return error_response(400, "invalid_request");
        }

        if (!may_alert(*member, action, *member + " " + text("key")))
        {
            return error_response(429, "too_many_alerts");
        }

        // The admin reads who says it: the message comes from the main, the words are of the member
        take({action, *member + " " + text("key"), *member + " says: " + start_of(text("title"), 300), start_of(text("detail"), 1000)});

        return {.body = "{}"};
    }
} // namespace

/**
 * Remember where the server keeps what fills its disk
 */
void ansekai::site::alerts::configure(const core::Config &config)
{
    std::set<std::string> seen;

    for (const std::string &folder : {config.storage_path.empty() ? std::string("storage") : config.storage_path, config.cache_path.empty() ? std::string("cache") : config.cache_path})
    {
        std::error_code error;
        auto real = std::filesystem::weakly_canonical(folder, error);

        if (!error && seen.insert(real.string()).second)
        {
            folders.push_back(real);
        }
    }

    marker = (folders.empty() ? std::filesystem::path(".") : folders.front()) / ".running";
    os_updates = config.os_updates_path;
    backup = std::filesystem::path(config.release_state_path) / "backup.json";
    copies = std::filesystem::path(config.release_state_path) / "copies.json";

    if (const char *api = std::getenv("ANSEKAI_TELEGRAM_API"); api != nullptr && *api != '\0')
    {
        telegram_api = api;
    }

    if (const char *every = std::getenv("ANSEKAI_ALERTS_EVERY"); every != nullptr && *every != '\0')
    {
        check_every = std::chrono::seconds(std::max(1, std::atoi(every)));
    }
}

/**
 * A problem that holds now
 */
void ansekai::site::alerts::raise(const std::string &key, const std::string &title, const std::string &detail)
{
    {
        std::scoped_lock lock(mutex);
        auto found = raised.find(key);

        if (found != raised.end() && found->second == title)
        {
            return;
        }

        raised[key] = title;
    }

    queue({"raise", key, title, detail});
}

/**
 * The problem is over
 */
void ansekai::site::alerts::clear(const std::string &key)
{
    {
        std::scoped_lock lock(mutex);

        if (raised.erase(key) == 0)
        {
            return;
        }
    }

    queue({"clear", key, "", ""});
}

/**
 * Something that happened once
 */
void ansekai::site::alerts::tell(const std::string &title, const std::string &detail)
{
    queue({"tell", "", title, detail});
}

/**
 * A start after a stop without a shutdown
 */
void ansekai::site::alerts::started()
{
    std::error_code error;

    if (std::filesystem::exists(marker, error))
    {
        tell(server_name() + " started again after it stopped without a shutdown", "It may have crashed or lost its power, see journalctl -u ansekai-backend");
    }

    std::ofstream(marker) << "running\n";
}

/**
 * A shutdown
 */
void ansekai::site::alerts::stopping()
{
    std::error_code error;

    std::filesystem::remove(marker, error);
}

/**
 * Look at the server and send what waits
 */
void ansekai::site::alerts::run(std::stop_token stop)
{
    std::mutex wait_mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(wait_mutex);
    auto checked = Clock::now() - check_every + std::min<std::chrono::seconds>(check_every, std::chrono::seconds(10)); // The first look waits for the start to settle
    int scylla_misses = 0;

    while (!wake.wait_for(lock, stop, kSendEvery, [] { return false; }))
    {
        try
        {
            if (Clock::now() - checked >= check_every)
            {
                checked = Clock::now();
                check(scylla_misses);
            }

            deliver();

            if (ansekai::site::settings()->role != "node")
            {
                remind();
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "alerts failed: " << error.what() << std::endl;
        }
    }
}

/**
 * Add the routes
 */
void ansekai::site::alerts::add_routes(Router &router)
{
    router.add("GET", "/api/health", health, RouteMode::Blocking);
    router.add("GET", "/api/admin/alerts", admin_get, RouteMode::Blocking);
    router.add("POST", "/api/admin/alerts", admin_set, RouteMode::Blocking);
    router.add("POST", "/api/admin/alerts/test", admin_test, RouteMode::Blocking);
    router.add("POST", "/api/network/alert", from_member, RouteMode::Blocking);
}
