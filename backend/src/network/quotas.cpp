#include "anteiku/network/quotas.hpp"

#include "anteiku/auth/plans.hpp"
#include "anteiku/network/homes.hpp"
#include "anteiku/site/site.hpp"
#include "anteiku/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iostream>
#include <map>
#include <set>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::db::Transaction;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr const char *kMain = "-"; // A ticket of the main itself names no user and no game
constexpr std::chrono::seconds kTicketLife(60);

namespace
{
    bool from_main(const Request &request)
    {
        auto ticket = anteiku::network::homes::read_ticket(request);

        return anteiku::site::settings()->role == "node" && ticket && ticket->user == kMain && ticket->game == kMain;
    }

    int64_t number(const json &value, const char *name)
    {
        auto field = value.find(name);

        return field != value.end() && field->is_number_integer() ? field->get<int64_t>() : 0;
    }

    // What this node keeps for every account with games on it, and the numbers of this month and the last one for the bill
    Response node_usage(const Request &request)
    {
        if (!from_main(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = anteiku::db::thread_connection();
        json accounts = json::array();
        json months = json::array();

        for (const auto &row : database.query("SELECT u.id, u.storage_bytes, u.file_bytes FROM users u WHERE EXISTS (SELECT 1 FROM games g WHERE g.owner_id = u.id)"))
        {
            accounts.push_back({{"user", *row[0]}, {"storageBytes", std::stoll(*row[1])}, {"fileBytes", std::stoll(*row[2])}});
        }

        for (const auto &row : database.query(
                 "WITH parts AS ("
                 "SELECT game_id, month, runs, 0::bigint AS read_bytes, 0::bigint AS write_bytes, 0::bigint AS download_bytes, 0::bigint AS upload_bytes, "
                 "0::bigint AS loop_byte_seconds FROM plugin_usage "
                 "UNION ALL SELECT game_id, month, 0, read_bytes, write_bytes, 0, 0, 0 FROM realtime_usage "
                 "UNION ALL SELECT game_id, month, 0, 0, 0, download_bytes, upload_bytes, 0 FROM storage_usage "
                 "UNION ALL SELECT game_id, month, 0, 0, 0, 0, 0, byte_seconds FROM loop_usage) "
                 "SELECT g.owner_id, to_char(p.month, 'YYYY-MM-DD'), sum(p.runs), sum(p.read_bytes), sum(p.write_bytes), sum(p.download_bytes), "
                 "sum(p.upload_bytes), sum(p.loop_byte_seconds) "
                 "FROM parts p JOIN games g ON g.id = p.game_id "
                 "WHERE p.month >= (date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month')::date "
                 "GROUP BY g.owner_id, p.month"))
        {
            months.push_back({{"user", *row[0]},
                              {"month", *row[1]},
                              {"runs", std::stoll(*row[2])},
                              {"readBytes", std::stoll(*row[3])},
                              {"writeBytes", std::stoll(*row[4])},
                              {"downloadBytes", std::stoll(*row[5])},
                              {"uploadBytes", std::stoll(*row[6])},
                              {"loopByteSeconds", std::stoll(*row[7])}});
        }

        return {.body = json{{"accounts", accounts}, {"months", months}}.dump()};
    }

    // The share of every account that the main gave this node, the checks of writes use it in place of the plan
    Response node_limits(const Request &request)
    {
        json body = json::parse(request.body, nullptr, false);

        if (!from_main(request))
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || !body.contains("limits") || !body["limits"].is_array())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = anteiku::db::thread_connection();
        Transaction transaction(database);

        for (const auto &limit : body["limits"])
        {
            if (!limit.is_object() || !limit.contains("user") || !limit["user"].is_string())
            {
                continue;
            }

            database.query("INSERT INTO account_limits (user_id, storage_bytes, file_bytes) "
                           "SELECT id, $2::bigint, $3::bigint FROM users WHERE id::text = $1 "
                           "ON CONFLICT (user_id) DO UPDATE SET storage_bytes = $2::bigint, file_bytes = $3::bigint, updated_at = now()",
                           {limit["user"].get<std::string>(), std::to_string(number(limit, "storageBytes")), std::to_string(number(limit, "fileBytes"))});
        }

        transaction.commit();

        return {.body = "{}"};
    }

    // Keep what a member said, an account it no longer has counts as nothing there
    void store_report(Database &database, const std::string &node, const json &report)
    {
        Transaction transaction(database);

        database.query("UPDATE node_usage SET storage_bytes = 0, file_bytes = 0, updated_at = now() WHERE node = $1", {node});

        for (const auto &account : report.value("accounts", json::array()))
        {
            database.query("INSERT INTO node_usage (node, user_id, storage_bytes, file_bytes) "
                           "SELECT $1, id, $3::bigint, $4::bigint FROM users WHERE id::text = $2 "
                           "ON CONFLICT (node, user_id) DO UPDATE SET storage_bytes = $3::bigint, file_bytes = $4::bigint, updated_at = now()",
                           {node, account.value("user", ""), std::to_string(number(account, "storageBytes")), std::to_string(number(account, "fileBytes"))});
        }

        for (const auto &month : report.value("months", json::array()))
        {
            database.query("INSERT INTO node_monthly (node, user_id, month, runs, read_bytes, write_bytes, download_bytes, upload_bytes, loop_byte_seconds) "
                           "SELECT $1, id, $3::date, $4::bigint, $5::bigint, $6::bigint, $7::bigint, $8::bigint, $9::bigint FROM users WHERE id::text = $2 "
                           "ON CONFLICT (node, user_id, month) DO UPDATE SET runs = $4::bigint, read_bytes = $5::bigint, write_bytes = $6::bigint, "
                           "download_bytes = $7::bigint, upload_bytes = $8::bigint, loop_byte_seconds = $9::bigint, updated_at = now()",
                           {node, month.value("user", ""), month.value("month", "1970-01-01"), std::to_string(number(month, "runs")),
                            std::to_string(number(month, "readBytes")), std::to_string(number(month, "writeBytes")),
                            std::to_string(number(month, "downloadBytes")), std::to_string(number(month, "uploadBytes")),
                            std::to_string(number(month, "loopByteSeconds"))});
        }

        transaction.commit();
    }
} // namespace

/**
 * Ask the members and give out the shares
 */
void anteiku::network::quotas::balance(Database &database)
{
    const std::string self = anteiku::site::settings()->node_name;
    std::map<std::string, std::set<std::string>> holders; // Account, the servers with its games
    std::set<std::string> members;

    for (const auto &row : database.query("SELECT DISTINCT owner_id::text, home FROM games WHERE state = 'ready' AND home <> ''"))
    {
        holders[*row[0]].insert(*row[1]);

        if (*row[1] != self)
        {
            members.insert(*row[1]);
        }
    }

    for (const auto &member : members)
    {
        if (anteiku::network::homes::down(member))
        {
            continue;
        }

        auto answer = anteiku::network::homes::call_member(member, "GET", "/api/network/usage", "", "", anteiku::network::homes::ticket(kMain, kMain, member, kTicketLife));
        json report = answer && answer->status == 200 ? json::parse(answer->body, nullptr, false) : json();

        if (report.is_object())
        {
            store_report(database, member, report);
        }
    }

    std::map<std::string, json> shares; // Member, the shares it gets

    for (const auto &[user, servers] : holders)
    {
        // Every game of the account is here, the plan itself is the limit
        if (servers.size() == 1 && servers.contains(self))
        {
            database.query("DELETE FROM account_limits WHERE user_id = $1", {user});
            continue;
        }

        const auto account = database.query("SELECT plan, storage_bytes, file_bytes FROM users WHERE id = $1", {user});

        if (account.empty())
        {
            continue;
        }

        const auto plan = *anteiku::auth::find_plan(*account.front()[0]);
        std::map<std::string, anteiku::usage::AccountBytes> used = {{self, {std::stoll(*account.front()[1]), std::stoll(*account.front()[2])}}};

        for (const auto &row : database.query("SELECT node, storage_bytes, file_bytes FROM node_usage WHERE user_id = $1", {user}))
        {
            used[*row[0]] = {std::stoll(*row[1]), std::stoll(*row[2])};
        }

        anteiku::usage::AccountBytes total = {0, 0};

        for (const auto &[server, bytes] : used)
        {
            total.storage += bytes.storage;
            total.files += bytes.files;
        }

        // What is left of the plan is split evenly, so the servers together can never go over it
        auto count = static_cast<int64_t>(servers.size());
        int64_t storage_share = std::max<int64_t>(plan.storage_bytes - total.storage, 0) / count;
        int64_t file_share = std::max<int64_t>(plan.file_bytes - total.files, 0) / count;

        for (const auto &server : servers)
        {
            auto bytes = used.contains(server) ? used[server] : anteiku::usage::AccountBytes{0, 0};
            int64_t storage = bytes.storage + storage_share;
            int64_t files = bytes.files + file_share;

            if (server == self)
            {
                database.query("INSERT INTO account_limits (user_id, storage_bytes, file_bytes) VALUES ($1, $2::bigint, $3::bigint) "
                               "ON CONFLICT (user_id) DO UPDATE SET storage_bytes = $2::bigint, file_bytes = $3::bigint, updated_at = now()",
                               {user, std::to_string(storage), std::to_string(files)});
            }
            else
            {
                shares[server].push_back({{"user", user}, {"storageBytes", storage}, {"fileBytes", files}});
            }
        }
    }

    for (const auto &[member, limits] : shares)
    {
        if (anteiku::network::homes::down(member))
        {
            continue;
        }

        auto answer = anteiku::network::homes::call_member(member, "POST", "/api/network/limits", json{{"limits", limits}}.dump(), "application/json",
                                                           anteiku::network::homes::ticket(kMain, kMain, member, kTicketLife));

        if (!answer || answer->status != 200)
        {
            std::cerr << "shares for " << member << " didn't arrive, it keeps the last ones" << std::endl;
        }
    }
}

/**
 * Put the totals of the account in a usage answer
 */
void anteiku::network::quotas::patch_usage(Database &database, const std::string &user_id, std::string &body)
{
    json usage = json::parse(body, nullptr, false);

    if (!usage.is_object() || !usage.contains("storage") || !usage.contains("files"))
    {
        return;
    }

    auto totals = anteiku::usage::account_totals(database, user_id);

    usage["storage"]["accountUsed"] = totals.storage;
    usage["files"]["accountBytes"] = totals.files;
    body = usage.dump();
}

/**
 * Add the routes the main calls on a node
 */
void anteiku::network::quotas::add_routes(Router &router)
{
    router.add("GET", "/api/network/usage", [](const Request &request) { return node_usage(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/limits", [](const Request &request) { return node_limits(request); }, RouteMode::Blocking);
}
