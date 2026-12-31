#include "ansekai/billing/use_page.hpp"

#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/billing/counted.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/critical.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/member_store.hpp"
#include "ansekai/usage/shared.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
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
using ansekai::usage::member_store::Apart;
using json = nlohmann::json;
namespace counted = ansekai::billing::counted;
namespace shared = ansekai::usage::shared;
namespace store = ansekai::usage::member_store;

/**
 * Constants
 */
constexpr std::size_t kMostOver = 100; // Accounts over their plan on the page, the furthest first
constexpr double kDrift = 1.25;        // What waits grows while the admin looks for the codes, by so much and
constexpr double kDriftDollars = 20;   // so many dollars. More than that isn't what the admin saw

namespace
{
    json account_json(Database &database, const std::string &id)
    {
        auto rows = database.query("SELECT COALESCE(email, ''), COALESCE(username, '') FROM users WHERE id = $1", {id});

        return {{"id", id}, {"email", rows.empty() ? "" : *rows.front()[0]}, {"username", rows.empty() ? "" : *rows.front()[1]}};
    }

    json servers_json(Database &database)
    {
        json list = json::array();
        std::string here = ansekai::site::settings()->node_name;
        // Without payments nobody writes down until when a server told its part, its own row says it
        auto until = shared::over_main() ? ansekai::usage::told_until() : std::nullopt;

        // What stands there of a server that had the name before says nothing about the one of now
        for (const auto &row : database.query("SELECT m.name, b.told_at, b.counts_from FROM (SELECT *, (extract(epoch FROM joined_at) * 1000)::bigint AS joined FROM network_members) m "
                                              "LEFT JOIN billing_servers b ON b.server = m.name AND b.told_at >= m.joined ORDER BY m.role, m.joined_at, m.name"))
        {
            int64_t told = row[1] ? std::stoll(*row[1]) : 0;

            if (until && until->contains(*row[0]))
            {
                told = std::max(told, until->at(*row[0]));
            }

            list.push_back({{"name", *row[0]}, {"here", *row[0] == here}, {"toldAt", told}, {"countsFrom", row[2] ? std::stoll(*row[2]) : 0}});
        }

        return list;
    }

    json over_json(Database &database, std::size_t &count)
    {
        json list = json::array();
        auto over = ansekai::usage::over_plan(database);

        count = over.size();
        over.resize(std::min(over.size(), kMostOver));

        for (const auto &account : over)
        {
            json servers = json::array();

            for (const auto &[server, bytes] : account.servers)
            {
                servers.push_back({{"name", server}, {"bytes", bytes}});
            }

            list.push_back({{"account", account_json(database, account.account)}, {"plan", account.plan}, {"kept", account.kept}, {"limit", account.limit}, {"servers", servers}});
        }

        return list;
    }

    Response show(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        json apart = json::array();

        for (const Apart &row : store::apart(database))
        {
            apart.push_back({{"server", row.server}, {"account", account_json(database, row.account)}, {"kind", row.kind}, {"dollars", row.dollars}, {"bytes", row.bytes}, {"since", row.since}});
        }

        std::size_t count = 0;
        json over = over_json(database, count);

        return {.body = json{{"overMain", shared::over_main()},
                             {"payments", counted::running(database).has_value()},
                             {"servers", servers_json(database)},
                             {"apart", apart},
                             {"over", over},
                             {"overCount", count}}
                            .dump()};
    }

    /**
     * What the admin decides
     */
    struct Decision
    {
        std::string server;
        std::string account;
        std::string kind;
        bool through = false;
        Apart row;
        bool free = false; // From before the use on that server counted or the payments of now ran, it has no price whatever the admin says
    };

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // The row the admin saw. One that grew far past it since then has to be looked at again
    std::expected<Decision, Response> read_decision(Database &database, const json &body)
    {
        Decision decision{text_field(body, "server"), text_field(body, "account"), text_field(body, "kind"), false, {}, false};

        if (!body.is_object() || !ansekai::core::is_uuid(decision.account) || decision.kind.empty() || !body.contains("through") || !body["through"].is_boolean() || !body.contains("dollars") ||
            !body["dollars"].is_number())
        {
            return std::unexpected(error_response(400, "invalid_request"));
        }

        decision.through = body["through"].get<bool>();

        auto rows = store::apart(database, decision.account, decision.kind, decision.server);

        if (!rows)
        {
            return std::unexpected(error_response(404, "nothing_waits"));
        }

        decision.row = *rows;

        if (double seen = body["dollars"].get<double>(); decision.through && !(decision.row.dollars <= seen * kDrift + kDriftDollars))
        {
            return std::unexpected(error_response(409, "use_changed"));
        }

        // By what the server had told before the first row that waits, like use that never waited: it may all be from the time after that
        decision.free = !counted::had_price(database, decision.server, decision.row.heard);

        return decision;
    }

    std::string terabytes(int64_t bytes)
    {
        return std::format("{:.2f} TB", static_cast<double>(bytes) / 1e12);
    }

    ansekai::site::critical::Words words_of(Database &database, const json &body, bool tr)
    {
        auto decision = read_decision(database, body);

        if (!decision)
        {
            return std::unexpected(decision.error());
        }

        using ansekai::site::critical::in_quotes;

        json account = account_json(database, decision->account);
        std::string name = in_quotes(account["email"] == "" ? account["username"].get<std::string>() : account["email"].get<std::string>());
        std::string server = in_quotes(decision->server);
        std::string money = std::format("${:.2f}", decision->row.dollars);

        if (decision->kind == shared::kSaves)
        {
            std::string kept = terabytes(decision->row.bytes);

            return decision->through ? std::vector<std::string>{tr ? name + " hesabının " + server + " sunucusunda " + kept + " tutmasına izin ver" : "Let the account " + name + " keep " + kept + " on the server " + server}
                                     : std::vector<std::string>{tr ? server + " sunucusunun " + name + " hesabı için söylediği " + kept + " miktarını yok say"
                                                                   : "Leave out the " + kept + " that the server " + server + " tells of the account " + name};
        }

        if (!decision->through)
        {
            return std::vector<std::string>{tr ? server + " sunucusunun " + name + " hesabı için bildirdiği " + money + " kullanımı geçersiz say" : "Throw away " + money + " of use that the server " + server + " tells of the account " + name,
                                            tr ? "Ay: " + decision->kind + ". Bu kullanım hiçbir zaman ücretlendirilmez" : "The month " + decision->kind + ". It is never charged"};
        }

        return std::vector<std::string>{tr ? server + " sunucusunun " + name + " hesabı için bildirdiği " + money + " kullanımı geçir" : "Let through " + money + " of use that the server " + server + " tells of the account " + name,
                                        decision->free ? (tr ? "Ay: " + decision->kind + ". Oradaki kullanım ücretli olmadan önceden kaldığı için ücretsizdir" : "The month " + decision->kind + ". It is from before the use there had a price, so it stays free")
                                                       : (tr ? "Ay: " + decision->kind + ". Hesabın diğer kullanımı gibi ücretlendirilir" : "The month " + decision->kind + ". It is charged like the other use of the account")};
    }

    Response decide(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        if (!ansekai::auth::is_json(request))
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        json body = ansekai::core::parse_json(request.body);
        Transaction transaction(database);

        // The server for itself: what it tells meanwhile waits, so the row that is looked at is the one that is decided
        ansekai::db::line_up(database, "usage of " + text_field(body, "server"));

        auto decision = read_decision(database, body);

        if (!decision)
        {
            return decision.error();
        }

        // The account before what is counted of it, like a limit that is set
        database.query("SELECT 1 FROM users WHERE id = $1 FOR NO KEY UPDATE", {decision->account});

        auto decided = store::decide(database, decision->account, decision->kind, decision->server, decision->through);

        if (!decided)
        {
            return error_response(404, "nothing_waits");
        }

        if (decision->kind != shared::kSaves && (!decision->through || decision->free))
        {
            counted::write_off(database, decision->account, decision->kind, decision->server, ansekai::usage::use_from(decided->numbers), decided->told_at);
        }

        // The limits know that it is free in the moment they count it, else the games of the account would stop until they do
        ansekai::billing::refresh_limits(database, decision->account);
        transaction.commit();
        ansekai::network::homes::push_user(database, decision->account);
        counted::refresh_later(decision->account);

        return {.body = "{}"};
    }
} // namespace

/**
 * Add the routes of the use on the Network page
 */
void ansekai::billing::add_use_routes(Router &router)
{
    router.add("GET", "/api/admin/network/usage", show, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/usage/decide", decide, RouteMode::Blocking);
    ansekai::site::critical::describe("/api/admin/network/usage/decide", words_of);
}
