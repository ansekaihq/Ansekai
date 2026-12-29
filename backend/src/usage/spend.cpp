#include "ansekai/usage/spend.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/loops/loops.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <set>
#include <shared_mutex>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::usage::SpendRules;
using ansekai::usage::Standing;
using json = nlohmann::json;

namespace
{
    // Games of this server that are over their limits, every request of a client asks
    std::shared_mutex blocked_mutex;
    std::set<std::string> blocked;
    std::set<std::string> stopped; // Past the hard limit, their loops and rooms were stopped

    int64_t cents_of(double dollars)
    {
        return std::llround(dollars * 100.0);
    }

    SpendRules parse_rules(const std::string &text)
    {
        SpendRules rules;
        json read = ansekai::core::parse_json(text);

        if (!read.is_object())
        {
            return rules;
        }

        rules.enforced = read.value("enforced", false);
        rules.credit = read.value("credit", int64_t(0));
        rules.free = read.value("free", int64_t(0));

        if (read.contains("waiting") && read["waiting"].is_object())
        {
            for (const auto &[server, cents] : read["waiting"].items())
            {
                rules.waiting[server] = cents.is_number_integer() ? cents.get<int64_t>() : 0;
            }
        }

        rules.account = read.value("account", int64_t(0));
        rules.hard = std::max(read.value("hard", int64_t(-1)), rules.account);
        rules.runs = read.value("runs", int64_t(-1));
        rules.multiplier = std::max(read.value("multiplier", 1.0), 1.0);

        if (read.contains("extraRegions") && read["extraRegions"].is_array())
        {
            for (const auto &game : read["extraRegions"])
            {
                if (game.is_string())
                {
                    rules.extra_regions.insert(game.get<std::string>());
                }
            }
        }

        if (read.contains("games") && read["games"].is_object())
        {
            for (const auto &[game, cents] : read["games"].items())
            {
                if (cents.is_number_integer())
                {
                    rules.games[game] = cents.get<int64_t>();
                }
            }
        }

        return rules;
    }

    // What the month of an account comes to under its rules, in cents
    int64_t used_under(Database &database, const std::string &user_id, const std::string &month, const SpendRules &rules, ansekai::usage::MonthSpend &spend)
    {
        auto plan = ansekai::auth::find_plan(*database.query("SELECT plan FROM users WHERE id = $1", {user_id}).front()[0]);
        std::set<std::string> left_out;
        int64_t kept = 0;

        for (const auto &[server, cents] : rules.waiting)
        {
            left_out.insert(server);
            kept += cents;
        }

        spend = ansekai::usage::month_spend(database, user_id, month, rules.runs >= 0 ? rules.runs : plan ? plan->included_runs : 0, rules.multiplier, left_out);

        return cents_of(spend.total) + kept;
    }

    std::string this_month(Database &database)
    {
        return *database.query("SELECT to_char(now() AT TIME ZONE 'UTC', 'YYYY-MM')").front()[0];
    }

    // The developer hears of a limit once a month, from the main that sends the mails
    void tell_once(Database &database, const std::string &user_id, const std::string &game_id, const std::string &month)
    {
        if (ansekai::site::settings()->role == "node")
        {
            return;
        }

        bool first = !database.query("INSERT INTO overage_notices (user_id, game_id, month) VALUES ($1, $2, $3::date) ON CONFLICT DO NOTHING RETURNING user_id",
                                     {user_id, game_id, month + "-01"})
                           .empty();

        if (!first)
        {
            return;
        }

        auto name = game_id.empty() ? ansekai::db::Rows{} : database.query("SELECT name FROM games WHERE id = $1", {game_id});

        ansekai::mail::send_to_user(database, user_id, ansekai::mail::templates::kOverageLimit, {{"game", name.empty() ? "" : *name.front()[0]}});
    }

    // The games of one account that are over their limits now, and those that are past the hard one
    void compare(Database &database, const std::string &user_id, const SpendRules &rules, const std::string &month, const std::string &self, std::set<std::string> &now_blocked,
                 std::set<std::string> &now_stopped)
    {
        ansekai::usage::MonthSpend spend;
        int64_t used = used_under(database, user_id, month, rules, spend);
        int64_t overage = std::max<int64_t>(used - rules.credit, 0);

        if (overage == 0)
        {
            return;
        }

        bool account_reached = overage >= rules.account;
        bool account_stopped = overage >= rules.hard;
        double weights = 0;

        for (const auto &[game, dollars] : spend.games)
        {
            weights += dollars;
        }

        for (const auto &game : database.query("SELECT id FROM games WHERE owner_id = $1 AND deleted_at IS NULL AND (home = '' OR home = $2)", {user_id, self}))
        {
            const std::string &game_id = *game[0];
            auto limit = rules.games.find(game_id);
            auto used_here = spend.games.find(game_id);

            // The overage is shared by the games in the measure of their use, a game that used nothing has no part of it
            double part = weights > 0 && used_here != spend.games.end() ? used_here->second / weights : 0;
            int64_t share = std::llround(static_cast<double>(overage) * part);
            bool reached = account_reached || share >= (limit == rules.games.end() ? 0 : limit->second);

            if (reached)
            {
                now_blocked.insert(game_id);
            }

            // Between the limit and the hard one nothing new starts and what runs ends by itself, past it that stops too
            if (account_stopped || share >= (limit == rules.games.end() ? 0 : limit->second) + rules.hard - rules.account)
            {
                now_stopped.insert(game_id);
            }
        }

        if (account_reached)
        {
            tell_once(database, user_id, "", month);
        }
    }

    // Work for one account, which may be deleted while it runs. Then there is nothing left to do for it, and the others still have their turn
    template <typename Work> void unless_gone(Work &&work)
    {
        try
        {
            work();
        }
        catch (const DatabaseError &error)
        {
            // A row that is gone, or one that would name the account that is
            if (error.state() != "02000" && error.state() != "23503")
            {
                throw;
            }
        }
    }
} // namespace

/**
 * Compare the use of the games of this server with their limits
 */
void ansekai::usage::check_limits(Database &database)
{
    std::string self = ansekai::site::settings()->node_name;
    std::string month = this_month(database);
    std::set<std::string> now_blocked;
    std::set<std::string> now_stopped;

    for (const auto &owner : database.query("SELECT DISTINCT u.id, u.spend_rules::text FROM games g JOIN users u ON u.id = g.owner_id "
                                            "WHERE g.deleted_at IS NULL AND (g.home = '' OR g.home = $1) AND u.spend_rules @> '{\"enforced\": true}'",
                                            {self}))
    {
        unless_gone([&] { compare(database, *owner[0], parse_rules(*owner[1]), month, self, now_blocked, now_stopped); });
    }

    std::set<std::string> started;
    std::set<std::string> ended;

    {
        std::unique_lock lock(blocked_mutex);

        std::ranges::set_difference(now_blocked, blocked, std::inserter(started, started.end()));
        std::ranges::set_difference(now_stopped, stopped, std::inserter(ended, ended.end()));
        blocked = std::move(now_blocked);
        stopped = std::move(now_stopped);
    }

    // Loops and rooms of a game past its hard limit stop, the developer starts them again after a limit goes up
    for (const auto &game_id : ended)
    {
        ansekai::loops::stop_game(game_id, "the overage limit is reached");
    }

    for (const auto &game_id : started)
    {
        auto owner = database.query("SELECT owner_id FROM games WHERE id = $1", {game_id});

        if (!owner.empty())
        {
            unless_gone([&] { tell_once(database, *owner.front()[0], game_id, month); });
        }
    }
}

/**
 * What use in regions above the free ones counts for
 */
double ansekai::usage::region_multiplier(int regions)
{
    return std::min(2.0 + 0.1 * std::max(regions - 2, 0), 3.0);
}

/**
 * The rules of an account
 */
SpendRules ansekai::usage::rules_of(Database &database, const std::string &user_id)
{
    auto rows = database.query("SELECT spend_rules::text FROM users WHERE id = $1", {user_id});

    return rows.empty() ? SpendRules{} : parse_rules(*rows.front()[0]);
}

/**
 * Where an account stands in the month that runs
 */
Standing ansekai::usage::standing_of(Database &database, const std::string &user_id)
{
    Standing standing;
    auto rows = database.query("SELECT spend_rules::text FROM users WHERE id = $1", {user_id});

    if (rows.empty())
    {
        return standing;
    }

    SpendRules rules = parse_rules(*rows.front()[0]);
    MonthSpend spend;

    standing.used = used_under(database, user_id, this_month(database), rules, spend);
    standing.credit = rules.credit;
    standing.free = rules.free;
    standing.overage = rules.enforced ? std::max<int64_t>(standing.used - rules.credit, 0) : 0;
    standing.reached = rules.enforced && standing.overage > 0 && standing.overage >= rules.account;

    return standing;
}

/**
 * Has a game used what its limits allow
 */
bool ansekai::usage::over_limit(const std::string &game_id)
{
    std::shared_lock lock(blocked_mutex);

    return blocked.contains(game_id);
}
