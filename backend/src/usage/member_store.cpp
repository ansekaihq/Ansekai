#include "ansekai/usage/member_store.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/brake.hpp"
#include "ansekai/usage/shared.hpp"
#include "ansekai/usage/usage.hpp"

#include <algorithm>
#include <chrono>
#include <deque>
#include <format>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::usage::Use;
using ansekai::usage::member_store::Apart;
using ansekai::usage::member_store::Decided;
using ansekai::usage::member_store::Outcome;
using ansekai::usage::member_store::Row;
using ansekai::usage::shared::kEverybody;
using ansekai::usage::shared::kSaves;
using ansekai::usage::shared::kTold;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;
namespace brake = ansekai::usage::brake;

/**
 * Constants
 */
constexpr const char *kRoute = "/api/network/usage";
constexpr std::size_t kRowsPerCall = 500;
constexpr std::size_t kRowsPerAnswer = 1000;
constexpr std::size_t kMaxRowsHeard = 200000; // What a node keeps of the others
constexpr std::size_t kMaxBody = 1024;        // Bytes of the numbers of a row, they are ten and a time
constexpr std::size_t kSignatureSize = 128;
constexpr std::size_t kMaxRegions = 100;      // Of one game, no plan gives more
constexpr int64_t kClockAhead = 60 * 1000;    // A call from a clock that is wrong by more isn't taken either
constexpr int64_t kReach = 30 * 1000;         // An answer reaches this far behind the last one: a row that was being written then has an earlier time
constexpr double kMostSaves = 1e12;           // Bytes one account may keep on one server before somebody looks
constexpr int kCallsPerMinute = 240;          // Of one server, all rows of a big one go in a few minutes
constexpr std::chrono::seconds kCallTime(10);
constexpr std::chrono::seconds kRoundTime(20); // What is left then goes with the next round, the limits of the games here are looked at in between
constexpr std::chrono::minutes kHearAll(10);   // Everything of the others is taken anew after this, so what is gone at the main goes here
constexpr std::chrono::minutes kOldMain(1);    // A main that doesn't know the route is asked this often
constexpr std::chrono::seconds kLookAfter(30);
constexpr int64_t kUntilOld = 60 * 60 * 1000; // A server says until when it told everything half a minute after that, never this much later
constexpr int64_t kDay = 24 * 60 * 60 * 1000;
constexpr int kProblemsInDay = 5;

namespace
{
    double dollars_an_hour = 20;

    // A row of this server, and one that was given to the main already stays: the same numbers don't go twice, and all of them go again to a main that lost them
    struct Own
    {
        json numbers;
        std::string body;
        std::string signature;
        int64_t at = 0;
    };

    using Key = std::pair<std::string, std::string>; // Account and kind

    struct Heard
    {
        std::string body;
        std::string signature;
        int64_t at = 0;
        std::optional<Use> most = {}; // The largest numbers the main took, when the row says less now

        bool operator==(const Heard &) const = default;
    };

    using HeardRows = std::map<Key, std::map<std::string, Heard>>; // By account and kind, and by server

    std::mutex mutex;
    std::string signs_as; // The name and the key the rows were signed with
    std::map<Key, Own> own;
    std::set<Key> waiting;              // Those the main doesn't have yet
    std::optional<int64_t> whole_until;  // Every month was told until then, it goes behind the last row
    HeardRows heard;                    // On a node, what the main gave

    // What a node knows of its talk with the main, only the thread that shares touches it
    struct Talk
    {
        int64_t told = 0;  // The last moment the main took as told
        int64_t since = 0; // By the clock of the main, what came to it later is new here. 0 asks for everything
        Clock::time_point all_at = {};
        Clock::time_point again_at = {};
        Clock::time_point old_until = {}; // The main is older than this and has no such route
        std::map<std::string, std::string> regions; // Of the games here, as the main has them
    };

    Talk talk;

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // The month a moment is in, and those before it, as YYYY-MM
    std::string month_of(int64_t at, int back = 0)
    {
        auto day = std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(std::chrono::system_clock::time_point(std::chrono::milliseconds(at))));

        return std::format("{:%Y-%m}", std::chrono::sys_days((day.year() / day.month() / 1) - std::chrono::months(back)));
    }

    // The first moment of a month, or of the one after it
    int64_t month_begins(const std::string &month, int after = 0)
    {
        auto first = std::chrono::year(std::stoi(month.substr(0, 4))) / std::stoi(month.substr(5, 2)) / 1;

        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::sys_days(first + std::chrono::months(after)).time_since_epoch()).count();
    }

    bool is_month(std::string_view kind)
    {
        auto digit = [](char letter) { return letter >= '0' && letter <= '9'; };

        return kind.size() == 7 && kind[4] == '-' && std::ranges::all_of(kind.substr(0, 4), digit) && std::ranges::all_of(kind.substr(5), digit) && kind.substr(5) >= "01" && kind.substr(5) <= "12";
    }

    std::string array_of(const std::set<std::string> &ids)
    {
        std::string list = "{";

        for (const std::string &id : ids)
        {
            list += (list.size() > 1 ? "," : "") + id;
        }

        return list + "}";
    }

    std::string text_at(const json &list, std::size_t index)
    {
        return list.is_array() && index < list.size() && list[index].is_string() ? list[index].get<std::string>() : "";
    }

    int64_t whole_in(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_number_integer() ? std::clamp<int64_t>(field->get<int64_t>(), 0, std::numeric_limits<int64_t>::max() / 4) : 0;
    }

    // The main of the network, empty on the main itself
    std::string main_of(Database &database)
    {
        if (ansekai::site::settings()->role != "node")
        {
            return "";
        }

        auto rows = database.query("SELECT name FROM network_members WHERE role = 'main' LIMIT 1");

        return rows.empty() ? "" : *rows.front()[0];
    }

    /**
     * The main
     */
    // A row as it came, once its shape and its signature were looked at
    struct Came
    {
        std::string account;
        std::string kind;
        std::string body;
        std::string signature;
        json numbers;
        int64_t at = 0;
    };

    // What the admin threw away of a month, and the largest numbers before that. A server that counts on from there goes on from those numbers, they are free. One
    // that tells less took them back: then the good ones count again, nobody has room for the difference
    struct Thrown
    {
        json numbers = json::object();
        json good = json::object();

        bool taken_back(const Use &told) const
        {
            return !numbers.empty() && ansekai::usage::use_from(numbers).above(told).any();
        }
    };

    struct ToWrite
    {
        Came told;
        brake::Mark mark;
        Thrown thrown = {};
    };

    // Rows that are good, all of one server in one statement. An older one changes nothing
    void write_rows(Database &database, const std::string &server, const std::vector<ToWrite> &rows)
    {
        if (rows.empty())
        {
            return;
        }

        json list = json::array();

        for (const ToWrite &row : rows)
        {
            list.push_back({{"account", row.told.account},
                            {"kind", row.told.kind},
                            {"body", row.told.body},
                            {"signature", row.told.signature},
                            {"told_at", row.told.at},
                            {"most", ansekai::usage::use_json(row.mark.most)},
                            {"used_until", row.mark.used_until},
                            {"rate", row.mark.rate},
                            {"thrown", row.thrown.numbers},
                            {"good", row.thrown.good}});
        }

        database.query("INSERT INTO usage_told (account, kind, server, body, signature, told_at, taken_at, most, used_until, rate, thrown, good) "
                       "SELECT r.account, r.kind, $1, r.body, r.signature, r.told_at, (extract(epoch FROM clock_timestamp()) * 1000)::bigint, r.most, r.used_until, r.rate, r.thrown, r.good "
                       "FROM jsonb_to_recordset($2::jsonb) AS r(account uuid, kind text, body text, signature text, told_at bigint, most jsonb, used_until bigint, rate int, thrown jsonb, good jsonb) "
                       "ON CONFLICT (account, kind, server) DO UPDATE SET body = EXCLUDED.body, signature = EXCLUDED.signature, told_at = EXCLUDED.told_at, taken_at = EXCLUDED.taken_at, "
                       "most = EXCLUDED.most, used_until = EXCLUDED.used_until, rate = EXCLUDED.rate, thrown = EXCLUDED.thrown, good = EXCLUDED.good WHERE usage_told.told_at < EXCLUDED.told_at",
                       {server, list.dump()});
    }

    // One row of a member, empty when nobody could make something of it. Its key was read once for all of them
    std::optional<Came> read_row(const json &row, const std::string &network, const std::string &server, const std::string &key, int64_t now)
    {
        Came told{text_at(row, 0), text_at(row, 1), text_at(row, 2), text_at(row, 3), nullptr, 0};
        bool about_itself = told.account == kEverybody;

        if (!is_uuid(told.account) || (about_itself ? told.kind != kTold : told.kind != kSaves && !is_month(told.kind)) || told.body.size() > kMaxBody || told.signature.size() != kSignatureSize ||
            !std::ranges::all_of(told.body, [](char letter) { return letter >= ' ' && letter <= '~'; }) ||
            !ansekai::auth::verify_signature(key, ansekai::usage::member_store::signed_text(network, told.account, told.kind, server, told.body), told.signature))
        {
            return std::nullopt;
        }

        told.numbers = ansekai::core::parse_json(told.body);

        if (!told.numbers.is_object() || !told.numbers.contains("at") || !told.numbers["at"].is_number_integer())
        {
            return std::nullopt;
        }

        told.at = told.numbers["at"].get<int64_t>();

        return told.at > 0 && told.at <= now + kClockAhead ? std::optional(told) : std::nullopt;
    }

    // The games an account has on a server, as this main knows them
    struct Games
    {
        int64_t first = 0;    // When the first one was made
        bool kept = false;    // One of them still has its data, deleted or not
        int64_t deleted = 0;  // When the last one was deleted, 0 while one is there
    };

    std::map<std::string, Games> games_on(Database &database, const std::string &server, const std::set<std::string> &accounts)
    {
        std::map<std::string, Games> games;

        for (const auto &row : database.query("SELECT owner_id, (extract(epoch FROM min(created_at)) * 1000)::bigint, bool_or(purged_at IS NULL), "
                                              "CASE WHEN bool_or(deleted_at IS NULL) THEN 0 ELSE (extract(epoch FROM max(deleted_at)) * 1000)::bigint END "
                                              "FROM games WHERE home = $1 AND owner_id = ANY($2::uuid[]) GROUP BY owner_id",
                                              {server, array_of(accounts)}))
        {
            games[*row[0]] = {std::stoll(*row[1]), *row[2] == "t", std::stoll(*row[3])};
        }

        return games;
    }

    // A server that tells use of accounts it has no game of, once a day: it is broken or in wrong hands
    void tell_strangers(const std::string &server, const std::string &account, std::size_t count)
    {
        static std::map<std::string, int64_t> told; // The day
        int64_t day = now_ms() / kDay;

        {
            std::scoped_lock lock(mutex);

            if (told[server] == day)
            {
                return;
            }

            told[server] = day;
        }

        ansekai::site::alerts::tell(server + " tells use of accounts that have no game there",
                                    "The account " + account + (count > 1 ? " and " + std::to_string(count - 1) + " others" : "") +
                                        ". None of it counts. A server in wrong hands does this: look at it, and take it out on the Network page when you don't know why.");
    }

    // Keep what a row says apart until the admin looked, the newest one of it. Until when the server had told everything before the first one stays beside it:
    // the server goes on telling, and later only this says whether the use came while it had a price
    void set_apart(Database &database, const std::string &server, const Came &told, double dollars, int64_t heard)
    {
        database.query("INSERT INTO usage_apart (account, kind, server, body, signature, told_at, dollars, since, heard) "
                       "SELECT $1, $2, $3, $4, $5, $6::bigint, $7::double precision, $8::bigint, $9::bigint WHERE EXISTS (SELECT 1 FROM users WHERE id = $1) "
                       "ON CONFLICT (account, kind, server) DO UPDATE SET body = EXCLUDED.body, signature = EXCLUDED.signature, told_at = EXCLUDED.told_at, dollars = EXCLUDED.dollars "
                       "WHERE usage_apart.told_at < EXCLUDED.told_at",
                       {told.account, told.kind, server, told.body, told.signature, std::to_string(told.at), std::format("{}", std::min(dollars, 1e15)), std::to_string(now_ms()), std::to_string(heard)});
    }

    // What is kept for a row that comes again
    struct Before
    {
        brake::Mark mark;
        int64_t at = 0;
        std::string signature;
        Thrown thrown;
    };

    struct Taken
    {
        bool again = false;             // The main lacks what it once had of this server, all of it has to come again
        std::vector<std::size_t> later; // Rows that can't be taken now, of a month that didn't begin here yet: signed anew they come with a later round
    };

    // Until when a server told everything is a moment of now that never goes back: how much may come at once goes by it. A server back from an old copy tells a
    // later one too, and its clock may have been corrected a little
    bool is_until(int64_t moment, const Came &row, int64_t last, int64_t now)
    {
        return moment >= last && moment <= row.at && now - moment <= kUntilOld;
    }

    // The rows of a server that left come where they stay, nobody tells them again: those of this name, or of every one. So do the ones of a server whose name
    // another one has now
    void put_aside(Database &database, const std::string &server = "")
    {
        database.query("WITH gone AS (DELETE FROM usage_told t WHERE t.server <> $1 AND ($2 = '' OR t.server = $2) AND NOT EXISTS "
                       "(SELECT 1 FROM network_members m WHERE m.name = t.server AND t.taken_at >= (extract(epoch FROM m.joined_at) * 1000)::bigint) RETURNING *) "
                       "INSERT INTO usage_left (account, kind, server, body, signature, told_at, taken_at, most) SELECT account, kind, server, body, signature, told_at, taken_at, most FROM gone "
                       "WHERE kind NOT IN ('saves', 'told') ON CONFLICT (account, kind, server) DO UPDATE SET body = EXCLUDED.body, signature = EXCLUDED.signature, told_at = EXCLUDED.told_at, "
                       "taken_at = EXCLUDED.taken_at, most = EXCLUDED.most WHERE usage_left.told_at < EXCLUDED.told_at",
                       {ansekai::site::settings()->node_name, server});
    }

    // The rows of a member, inside a transaction that has the member for itself
    Taken take_rows(Database &database, const std::string &server, const std::vector<std::optional<Came>> &rows, int64_t last)
    {
        // What a server told that had this name before says nothing about this one, neither what it may tell at once nor what counts already
        put_aside(database, server);

        Taken taken;
        std::set<std::string> accounts;
        std::map<Key, std::size_t> newest; // A row that is in the call twice counts once
        int64_t now = now_ms();

        for (std::size_t index = 0; index < rows.size(); index++)
        {
            if (!rows[index])
            {
                continue;
            }

            accounts.insert(rows[index]->account);

            auto [place, first] = newest.try_emplace({rows[index]->account, rows[index]->kind}, index);

            if (!first && rows[place->second]->at < rows[index]->at)
            {
                place->second = index;
            }
        }

        auto games = games_on(database, server, accounts);
        std::map<Key, Before> before;
        std::map<Key, std::string> set_aside;                  // What the admin said about it, empty while nobody did
        int64_t until = 0;

        for (const auto &row : database.query("SELECT body FROM usage_told WHERE account = $1 AND kind = $2 AND server = $3", {kEverybody, kTold, server}))
        {
            until = whole_in(ansekai::core::stored_json(*row[0]), "until");
        }

        for (const auto &row : database.query("SELECT account, kind, told_at, most::text, used_until, rate, signature, thrown::text, good::text FROM usage_told WHERE server = $1 AND account = ANY($2::uuid[])",
                                              {server, array_of(accounts)}))
        {
            before[{*row[0], *row[1]}] = {{ansekai::usage::use_from(ansekai::core::stored_json(*row[3])), std::stoll(*row[4]), std::stoi(*row[5])}, std::stoll(*row[2]), *row[6],
                                          {ansekai::core::stored_json(*row[7]), ansekai::core::stored_json(*row[8])}};
        }

        for (const auto &row : database.query("SELECT account, kind, COALESCE(decided, '') FROM usage_apart WHERE server = $1 AND account = ANY($2::uuid[])", {server, array_of(accounts)}))
        {
            set_aside[{*row[0], *row[1]}] = *row[2];
        }

        taken.again = last > until;

        std::vector<ToWrite> good;
        std::optional<Came> about_itself;
        std::vector<std::string> strangers;
        std::string this_month = month_of(now);
        std::string oldest = month_of(now, 2);

        for (const auto &[key, index] : newest)
        {
            const Came &told = *rows[index];
            auto old = before.find(key);
            bool apart = set_aside.contains(key);

            if (told.account == kEverybody)
            {
                about_itself = told;
                continue;
            }

            // The same row once more, its answer got lost. Another one that is older comes again with the time of then: a clock went back a little
            if (old != before.end() && old->second.at >= told.at)
            {
                if (old->second.signature != told.signature)
                {
                    taken.later.push_back(index);
                }

                continue;
            }

            auto here = games.find(told.account);
            bool saves = told.kind == kSaves;
            double bytes = saves ? ansekai::usage::shared::number(told.numbers, "storage") + ansekai::usage::shared::number(told.numbers, "files") : 0;
            Use use = saves ? Use{} : ansekai::usage::use_from(told.numbers);

            if (here == games.end())
            {
                // A game that was given up before it opened may have left an account without anything on its server
                if (bytes > 0 || use.any())
                {
                    strangers.push_back(told.account);
                }

                continue;
            }

            if (saves)
            {
                if (!here->second.kept)
                {
                    continue;
                }

                bool fits = bytes <= kMostSaves;

                if (fits || (apart && set_aside[key] == "through"))
                {
                    good.push_back({told, {}});
                }
                else if (!apart || set_aside[key].empty())
                {
                    set_apart(database, server, told, 0, until);
                }

                if (fits && apart)
                {
                    database.query("DELETE FROM usage_apart WHERE account = $1 AND kind = $2 AND server = $3", {told.account, told.kind, server});
                }

                continue;
            }

            if (told.kind > this_month)
            {
                taken.later.push_back(index);
                continue;
            }

            int64_t begins = month_begins(told.kind);

            // Nobody is charged for that month anymore, or every game of the account there was deleted before it. A day more, its server may have heard of it late
            if (told.kind < oldest || (here->second.deleted != 0 && here->second.deleted < begins - kDay))
            {
                continue;
            }

            auto mark = old == before.end() ? std::nullopt : std::optional(old->second.mark);
            Thrown thrown = old == before.end() ? Thrown{} : old->second.thrown;

            if (thrown.taken_back(use))
            {
                mark->most = ansekai::usage::use_from(thrown.good);
                thrown.numbers = json::object();
            }

            auto verdict = brake::look(mark, use, {std::max(begins, here->second.first), month_begins(told.kind, 1), until, now}, dollars_an_hour);

            // What waits for the admin goes on waiting, time alone lets nothing through
            if ((verdict.takes && !apart) || verdict.dollars == 0)
            {
                good.push_back({told, verdict.mark, thrown});

                if (apart)
                {
                    database.query("DELETE FROM usage_apart WHERE account = $1 AND kind = $2 AND server = $3", {told.account, told.kind, server});
                }
            }
            else
            {
                set_apart(database, server, told, verdict.dollars, until);
            }
        }

        write_rows(database, server, good);

        // Until when it told everything only counts when everything is here
        if (about_itself && !taken.again && taken.later.empty() && is_until(whole_in(about_itself->numbers, "until"), *about_itself, until, now))
        {
            write_rows(database, server, {{*about_itself, {}}});
        }

        std::ranges::sort(taken.later);

        if (!strangers.empty())
        {
            tell_strangers(server, strangers.front(), strangers.size());
        }

        return taken;
    }

    // The regions the games of a server picked for their rooms, the bill reads them here. Only regions of the network and only of games that live there
    void take_regions(Database &database, const std::string &server, const json &regions)
    {
        std::set<std::string> known;

        for (const auto &row : database.query("SELECT DISTINCT region FROM network_members WHERE region <> ''"))
        {
            known.insert(*row[0]);
        }

        for (const auto &[game, picked] : regions.items())
        {
            if (!is_uuid(game) || !picked.is_array())
            {
                continue;
            }

            std::vector<std::string> list;

            for (const json &region : picked)
            {
                if (region.is_string() && known.contains(region.get<std::string>()) && std::ranges::find(list, region.get<std::string>()) == list.end() && list.size() < kMaxRegions)
                {
                    list.push_back(region.get<std::string>());
                }
            }

            database.query("UPDATE games SET room_regions = ARRAY(SELECT json_array_elements_text($3::json)) WHERE id = $1 AND home = $2 "
                           "AND room_regions IS DISTINCT FROM ARRAY(SELECT json_array_elements_text($3::json))",
                           {game, server, json(list).dump()});
        }
    }

    // The largest numbers of a month when its row says less now, like after an old copy of that server came back. The bill has them, so the limits count them
    // too: a server that tells less gives nobody back what was used, or thrown away by the admin
    std::optional<Use> more_than_told(const std::string &kind, const std::string &body, const std::string &most)
    {
        if (kind == kSaves)
        {
            return std::nullopt;
        }

        Use largest = ansekai::usage::use_from(ansekai::core::stored_json(most));

        return largest.above(ansekai::usage::use_from(ansekai::core::stored_json(body))).any() ? std::optional(largest) : std::nullopt;
    }

    // The rows a server hears: those of the others for the accounts that have a game on it. The rest of the network is nothing it has to know
    json rows_for(Database &database, const std::string &server, int64_t since, const json &after)
    {
        // The clock before the rows
        int64_t now = std::stoll(*database.query("SELECT (extract(epoch FROM clock_timestamp()) * 1000)::bigint").front()[0]);
        int64_t from = since == 0 ? 0 : std::max<int64_t>(std::min(since, now) - kReach, 0);
        bool goes_on = after.is_array() && after.size() == 4 && after[0].is_number_integer() && is_uuid(text_at(after, 1));
        json answer = {{"now", now}, {"rows", json::array()}};

        // An account whose first game there was made a moment ago is new to that server, so are all rows of it
        auto rows = database.query("WITH accounts AS (SELECT owner_id, (extract(epoch FROM max(created_at)) * 1000)::bigint AS newest FROM games WHERE home = $1 AND purged_at IS NULL GROUP BY owner_id) "
                                   "SELECT t.account, t.kind, t.server, t.body, t.signature, t.taken_at, t.most::text FROM "
                                   "(SELECT account, kind, server, body, signature, taken_at, most FROM usage_told UNION ALL "
                                   "SELECT account, kind, server, body, signature, taken_at, most FROM usage_left l WHERE NOT EXISTS (SELECT 1 FROM usage_told n WHERE n.account = l.account AND n.kind = l.kind AND n.server = l.server)) t "
                                   "JOIN accounts a ON a.owner_id = t.account "
                                   "WHERE t.server <> $1 AND t.kind IN ('saves', $2) AND (t.taken_at >= $3::bigint OR a.newest >= $3::bigint) "
                                   "AND ($4 = '' OR (t.taken_at, t.account, t.kind, t.server) > ($5::bigint, $6::uuid, $7, $8)) "
                                   "AND (t.kind = 'saves' OR NOT EXISTS (SELECT 1 FROM billing_spans WHERE ended_at IS NULL) "
                                   "OR EXISTS (SELECT 1 FROM billing_servers b WHERE b.server = t.server AND b.counts_from IS NOT NULL)) "
                                   "ORDER BY t.taken_at, t.account, t.kind, t.server LIMIT $9::int",
                                   {server, month_of(now), std::to_string(from), goes_on ? "on" : "", goes_on ? std::to_string(after[0].get<int64_t>()) : "0", goes_on ? text_at(after, 1) : kEverybody,
                                    text_at(after, 2), text_at(after, 3), std::to_string(kRowsPerAnswer)});

        for (const auto &row : rows)
        {
            answer["rows"].push_back({*row[0], *row[1], *row[2], *row[3], *row[4]});

            if (auto most = more_than_told(*row[1], *row[3], *row[6]))
            {
                answer["rows"].back().push_back(ansekai::usage::use_json(*most));
            }
        }

        if (rows.size() == kRowsPerAnswer)
        {
            const auto &end = rows.back();

            answer["after"] = {std::stoll(*end[5]), *end[0], *end[1], *end[2]};
        }

        return answer;
    }

    // One call of a member at a time, and so many in a minute: whatever a server does, it takes one thread of the main and no more
    class Turn
    {
    public:
        explicit Turn(std::string member) : member_(std::move(member))
        {
            std::scoped_lock lock(mutex_);
            auto &calls = calls_[member_];

            while (!calls.empty() && Clock::now() - calls.front() > std::chrono::minutes(1))
            {
                calls.pop_front();
            }

            mine_ = calls.size() < kCallsPerMinute && busy_.insert(member_).second;

            if (mine_)
            {
                calls.push_back(Clock::now());
            }
        }

        ~Turn()
        {
            if (mine_)
            {
                std::scoped_lock lock(mutex_);

                busy_.erase(member_);
            }
        }

        Turn(const Turn &) = delete;
        Turn &operator=(const Turn &) = delete;

        bool mine() const
        {
            return mine_;
        }

    private:
        static inline std::mutex mutex_;
        static inline std::set<std::string> busy_;
        static inline std::map<std::string, std::deque<Clock::time_point>> calls_;

        std::string member_;
        bool mine_ = false;
    };

    // The regions the main has for the games of a server, so one that started again finds the ones that changed meanwhile
    json regions_of(Database &database, const std::string &server)
    {
        json regions = json::object();

        for (const auto &row : database.query("SELECT id, array_to_json(room_regions)::text FROM games WHERE home = $1 AND deleted_at IS NULL AND room_regions <> '{}' ORDER BY id LIMIT $2::int",
                                              {server, std::to_string(kRowsPerAnswer)}))
        {
            regions[*row[0]] = ansekai::core::stored_json(*row[1]);
        }

        return regions;
    }

    // A member gives its rows to the main and hears those of the others
    Response take(const Request &request)
    {
        auto settings = ansekai::site::settings();
        auto member = settings->role == "main" && ansekai::usage::member_store::used() ? ansekai::rooms::network::caller(request) : std::nullopt;

        if (!member)
        {
            return error_response(404, "not_found");
        }

        Turn turn(*member);

        if (!turn.mine())
        {
            return error_response(429, "one_at_a_time");
        }

        // Over the connections between members a call may be larger than any honest one of these
        json body = request.body.size() <= ansekai::http::kMaxLargeRequestSize ? ansekai::core::parse_json(request.body) : json();
        json none = json::array();
        const json &rows = body.is_object() && body.contains("rows") ? body["rows"] : none;

        if (!body.is_object() || !rows.is_array() || rows.size() > kRowsPerCall + 1)
        {
            return error_response(400, "invalid_request");
        }

        // The signatures before the database: they take the time of the CPU and hold nothing
        std::string key = ansekai::network::member_key(*member);
        std::vector<std::optional<Came>> told;
        int64_t now = now_ms();

        for (const json &row : rows)
        {
            told.push_back(read_row(row, settings->network_id, *member, key, now));
        }

        auto &database = ansekai::db::thread_connection();
        json answer;

        ansekai::db::again_on_deadlock([&]
        {
            Transaction transaction(database);

            ansekai::db::line_up(database, "usage of " + *member);

            Taken taken = take_rows(database, *member, told, whole_in(body, "last"));

            if (body.contains("regions") && body["regions"].is_object() && body["regions"].size() <= kRowsPerCall)
            {
                take_regions(database, *member, body["regions"]);
            }

            transaction.commit();
            answer = rows_for(database, *member, whole_in(body, "since"), body.contains("after") ? body["after"] : json());
            answer["again"] = taken.again;
            answer["later"] = taken.later;

            if (whole_in(body, "since") == 0 && !body.contains("after"))
            {
                answer["regions"] = regions_of(database, *member);
            }
        });

        return {.body = answer.dump()};
    }

    // What of the rows nobody needs anymore goes, those of a server that left come where they stay, and the admins hear of what waits
    void tidy(Database &database)
    {
        std::string oldest = month_of(now_ms(), 2);

        put_aside(database);
        database.query("DELETE FROM usage_told WHERE kind NOT IN ('saves', 'told') AND kind < $1", {oldest});
        database.query("DELETE FROM usage_left WHERE kind < $1", {oldest});
        database.query("DELETE FROM usage_told t WHERE t.kind = 'saves' AND NOT EXISTS (SELECT 1 FROM games g WHERE g.owner_id = t.account AND g.home = t.server AND g.purged_at IS NULL)");
        // What waits of a server that is out waits for nothing: it is never charged
        database.query("DELETE FROM usage_apart a WHERE (a.kind <> 'saves' AND a.kind < $1) OR NOT EXISTS "
                       "(SELECT 1 FROM network_members m WHERE m.name = a.server AND a.since >= (extract(epoch FROM m.joined_at) * 1000)::bigint)",
                       {oldest});

        // One problem for each server, whatever the number of accounts. The page has them all. A server that says too much, takes it back and says it again
        // tells the admins five times a day and not every minute: then its problem stays for the day
        struct Raised
        {
            int64_t day = 0;
            int times = 0;
            bool up = false;
        };

        static std::map<std::string, Raised> raised;
        std::set<std::string> now;
        int64_t day = now_ms() / kDay;

        for (const auto &row : database.query("SELECT a.server, count(*), min(COALESCE(NULLIF(u.username, ''), u.id::text)) FROM usage_apart a JOIN users u ON u.id = a.account "
                                              "WHERE a.decided IS NULL GROUP BY a.server"))
        {
            int64_t others = std::stoll(*row[1]) - 1;

            Raised &problem = raised[*row[0]];

            now.insert(*row[0]);
            problem = {day, (problem.day == day ? problem.times : 0) + (problem.up ? 0 : 1), true};
            ansekai::site::alerts::raise("usage " + *row[0], *row[0] + " tells more use than it should",
                                         "The account " + *row[2] + (others > 0 ? " and " + std::to_string(others) + " others" : "") +
                                             ". It isn't charged until you looked: the Network page lists it and lets it through or throws it away.");
        }

        for (auto &[server, problem] : raised)
        {
            if (problem.up && !now.contains(server) && (problem.times < kProblemsInDay || problem.day != day))
            {
                ansekai::site::alerts::clear("usage " + server);
                problem.up = false;
            }
        }
    }

    /**
     * Every server
     */
    Apart apart_from(const ansekai::db::Row &row)
    {
        json numbers = ansekai::core::stored_json(*row[4]);
        double bytes = ansekai::usage::shared::number(numbers, "storage") + ansekai::usage::shared::number(numbers, "files");

        return {*row[0], *row[1], *row[2], std::stod(*row[3]), static_cast<int64_t>(std::min(bytes, 1e18)), std::stoll(*row[5]), std::stoll(*row[6])};
    }

    struct Batch
    {
        json rows = json::array();
        std::vector<std::pair<Key, std::string>> keys; // With the signature that went, the numbers may be others by the time the answer is here
        std::optional<int64_t> told;
        std::vector<ToWrite> written; // The same for the database of the main itself
    };

    json row_json(const Key &key, const Own &row)
    {
        return {key.first, key.second, row.body, row.signature};
    }

    Own signed_row(const std::string &account, const std::string &kind, json numbers)
    {
        auto settings = ansekai::site::settings();
        Own row;

        row.numbers = numbers;
        row.at = now_ms();
        numbers["at"] = row.at;
        row.body = numbers.dump();
        row.signature = ansekai::auth::sign(settings->member_private, ansekai::usage::member_store::signed_text(settings->network_id, account, kind, settings->node_name, row.body));

        return row;
    }

    // What goes next. The row that says until when everything was told is the last one of all
    Batch next_batch()
    {
        std::scoped_lock lock(mutex);
        Batch batch;
        std::size_t bytes = 0;

        for (const Key &key : waiting)
        {
            const Own &row = own.at(key);

            bytes += row.body.size() + row.signature.size() + 100;

            if (batch.keys.size() == kRowsPerCall || bytes > ansekai::rooms::network::kMaxCallList)
            {
                break;
            }

            batch.rows.push_back(row_json(key, row));
            batch.keys.emplace_back(key, row.signature);
            batch.written.push_back({{key.first, key.second, row.body, row.signature, row.numbers, row.at}, {}});
        }

        if (whole_until && batch.keys.size() == waiting.size())
        {
            Own row = signed_row(kEverybody, kTold, {{"until", *whole_until}});

            batch.rows.push_back(row_json({kEverybody, kTold}, row));
            batch.written.push_back({{kEverybody, kTold, row.body, row.signature, row.numbers, row.at}, {}});
            batch.told = whole_until;
        }

        return batch;
    }

    void was_given(const Batch &batch, const std::set<std::size_t> &later)
    {
        std::scoped_lock lock(mutex);

        for (std::size_t index = 0; index < batch.keys.size(); index++)
        {
            auto row = own.find(batch.keys[index].first);

            if (row == own.end() || row->second.signature != batch.keys[index].second)
            {
                continue;
            }

            if (later.contains(index))
            {
                row->second = signed_row(row->first.first, row->first.second, row->second.numbers);
            }
            else
            {
                waiting.erase(batch.keys[index].first);
            }
        }

        if (batch.told && later.empty() && whole_until == batch.told)
        {
            whole_until.reset();
        }
    }

    // All rows go again, to a main that has less of them than it said it took
    void give_all()
    {
        std::scoped_lock lock(mutex);

        for (const auto &[key, row] : own)
        {
            waiting.insert(key);
        }

        whole_until.reset();
    }

    // The regions the games here picked for their rooms, those the main doesn't have like this
    json regions_to_give(Database &database)
    {
        json changed = json::object();
        std::map<std::string, std::string> now;

        for (const auto &row : database.query("SELECT id, array_to_json(room_regions)::text FROM games WHERE home = $1 AND deleted_at IS NULL AND room_regions <> '{}'", {ansekai::site::settings()->node_name}))
        {
            now[*row[0]] = *row[1];
        }

        for (const auto &[game, regions] : now)
        {
            if (auto known = talk.regions.find(game); changed.size() < kRowsPerCall && (known == talk.regions.end() || known->second != regions))
            {
                changed[game] = json::parse(regions);
            }
        }

        // A game that went back to the region it lives in. A deleted one keeps what it picked, the bill of its last month goes by it
        std::set<std::string> without;

        for (const auto &[game, regions] : talk.regions)
        {
            if (!now.contains(game) && regions != "[]")
            {
                without.insert(game);
            }
        }

        if (without.empty())
        {
            return changed;
        }

        for (const auto &row : database.query("SELECT id FROM games WHERE id = ANY($1::uuid[]) AND home = $2 AND deleted_at IS NULL", {array_of(without), ansekai::site::settings()->node_name}))
        {
            if (changed.size() < kRowsPerCall)
            {
                changed[*row[0]] = json::array();
            }
        }

        return changed;
    }

    // The rows of an answer, only the shape is looked at: whoever reads them looks at the signature
    void read_rows(const json &rows, HeardRows &into)
    {
        for (const json &row : rows)
        {
            Key key{text_at(row, 0), text_at(row, 1)};
            std::string server = text_at(row, 2);
            Heard told{text_at(row, 3), text_at(row, 4), 0};

            if (!is_uuid(key.first) || (key.second != kSaves && !is_month(key.second)) || server.empty() || server.size() > 300 || told.body.size() > kMaxBody || told.signature.size() != kSignatureSize ||
                (into.size() >= kMaxRowsHeard && !into.contains(key)))
            {
                continue;
            }

            told.at = whole_in(ansekai::core::parse_json(told.body), "at");

            if (row.size() > 5 && row[5].is_object())
            {
                told.most = ansekai::usage::use_from(row[5]);
            }

            Heard &last = into[key][server];

            if (told.at >= last.at)
            {
                last = std::move(told);
            }
        }
    }

    const std::map<std::string, Heard> &servers_in(const HeardRows &rows, const Key &key)
    {
        static const std::map<std::string, Heard> kNone;
        auto found = rows.find(key);

        return found == rows.end() ? kNone : found->second;
    }

    // Keep what the main gave, in memory and in the table of this server: when it starts again while the main is away it still knows what accounts used and keep
    // elsewhere. With everything what isn't in it goes. Only the thread that shares changes what was heard, so it reads it without the lock
    void keep_heard(Database &database, const HeardRows &fresh, bool everything)
    {
        json changed = json::array();
        json gone = json::array();
        HeardRows news;

        for (const auto &[key, servers] : fresh)
        {
            if (!everything && heard.size() + news.size() >= kMaxRowsHeard && !heard.contains(key))
            {
                continue;
            }

            for (const auto &[server, row] : servers)
            {
                const auto &known = servers_in(heard, key);

                if (auto last = known.find(server); last != known.end() && (last->second == row || (!everything && last->second.at > row.at)))
                {
                    continue;
                }

                changed.push_back({{"account", key.first}, {"kind", key.second}, {"server", server}, {"body", row.body}, {"signature", row.signature}, {"told_at", row.at},
                                   {"most", row.most ? ansekai::usage::use_json(*row.most) : json::object()}});
                news[key][server] = row;
            }
        }

        for (const auto &[key, servers] : heard)
        {
            for (const auto &[server, row] : servers)
            {
                if (everything && !servers_in(fresh, key).contains(server))
                {
                    gone.push_back({{"account", key.first}, {"kind", key.second}, {"server", server}});
                }
            }
        }

        // The table first, a round that fails here is done again
        for (std::size_t start = 0; start < changed.size(); start += kRowsPerAnswer)
        {
            json some(changed.begin() + static_cast<std::ptrdiff_t>(start), changed.begin() + static_cast<std::ptrdiff_t>(std::min(changed.size(), start + kRowsPerAnswer)));

            database.query("INSERT INTO usage_told (account, kind, server, body, signature, told_at, taken_at, most) "
                           "SELECT r.account, r.kind, r.server, r.body, r.signature, r.told_at, (extract(epoch FROM clock_timestamp()) * 1000)::bigint, r.most "
                           "FROM jsonb_to_recordset($1::jsonb) AS r(account uuid, kind text, server text, body text, signature text, told_at bigint, most jsonb) "
                           "ON CONFLICT (account, kind, server) DO UPDATE SET body = EXCLUDED.body, signature = EXCLUDED.signature, told_at = EXCLUDED.told_at, taken_at = EXCLUDED.taken_at, "
                           "most = EXCLUDED.most",
                           {some.dump()});
        }

        if (!gone.empty())
        {
            database.query("DELETE FROM usage_told t USING jsonb_to_recordset($1::jsonb) AS r(account uuid, kind text, server text) WHERE t.account = r.account AND t.kind = r.kind AND t.server = r.server",
                           {gone.dump()});
        }

        std::scoped_lock lock(mutex);

        if (everything)
        {
            heard = fresh;
        }

        for (auto &[key, servers] : news)
        {
            for (auto &[server, row] : servers)
            {
                heard[key][server] = std::move(row);
            }
        }
    }

    // One round of a node with the main
    Outcome talk_to(Database &database, const std::string &main)
    {
        auto began = Clock::now();

        if (began < talk.old_until)
        {
            return Outcome::Silent;
        }

        bool everything = talk.since == 0 || began - talk.all_at >= kHearAll;
        HeardRows fresh;
        int64_t since = everything ? 0 : talk.since;
        int64_t next_since = 0;
        json after;        // Where the last answer ended, when there was more to hear
        bool heard_all = false;

        while (Clock::now() - began < kRoundTime)
        {
            Batch batch = next_batch();
            json regions = regions_to_give(database);
            json body = {{"rows", batch.rows}, {"last", talk.told}, {"since", since}, {"regions", regions}};

            if (!after.is_null())
            {
                body["after"] = after;
            }

            auto answer = ansekai::rooms::network::call(main, kRoute, body, kCallTime);

            if (!answer)
            {
                // A main from before this: every server gives each account the whole plan, as it did until now
                if (answer.error().status == 404)
                {
                    talk.old_until = Clock::now() + kOldMain;
                    talk.told = 0;
                    talk.regions.clear();
                    give_all();

                    // The same answer comes while the clock of this server is wrong or after it was taken out. Only an older main never knew the route, and what
                    // it gave before it went back to that release gets no news anymore
                    auto health = ansekai::network::gossip::health();

                    if (auto known = health.find(main); known != health.end() && ansekai::network::protocol::is_older(known->second.software, ansekai::network::protocol::software()))
                    {
                        keep_heard(database, {}, true);
                        talk.since = 0;

                        return Outcome::Alone;
                    }
                }

                return Outcome::Silent;
            }

            // Once a minute at most, a main that says so all the time would have this server send everything for ever
            if (answer->contains("again") && (*answer)["again"] == true)
            {
                if (talk.again_at != Clock::time_point{} && began - talk.again_at < std::chrono::minutes(1))
                {
                    return Outcome::Silent;
                }

                std::cerr << main << " lost what accounts use here, all of it goes there again" << std::endl;
                talk.again_at = began;
                talk.told = 0;
                talk.regions.clear();
                give_all();
                continue;
            }

            std::set<std::size_t> later;

            for (const json &index : answer->contains("later") && (*answer)["later"].is_array() ? (*answer)["later"] : json::array())
            {
                if (index.is_number_unsigned())
                {
                    later.insert(index.get<std::size_t>());
                }
            }

            was_given(batch, later);

            if (batch.told && later.empty())
            {
                talk.told = std::max(talk.told, *batch.told);
            }

            const json known = answer->contains("regions") && (*answer)["regions"].is_object() ? (*answer)["regions"] : json::object();

            for (const auto &[game, picked] : known.items())
            {
                if (is_uuid(game) && picked.is_array())
                {
                    talk.regions[game] = picked.dump();
                }
            }

            for (const auto &[game, picked] : regions.items())
            {
                talk.regions[game] = picked.dump();
            }

            if (answer->contains("rows") && (*answer)["rows"].is_array())
            {
                HeardRows some;

                read_rows((*answer)["rows"], everything ? fresh : some);

                if (!everything)
                {
                    keep_heard(database, some, false);
                }
            }

            next_since = next_since == 0 ? whole_in(*answer, "now") : next_since;

            // What comes while the rest is given is asked for once more by the next round, it goes on from the first answer of this one
            if (!heard_all)
            {
                after = answer->contains("after") ? (*answer)["after"] : json();
                heard_all = after.is_null();
                since = heard_all ? next_since : since;
            }

            std::scoped_lock lock(mutex);

            // Rows of a month that didn't begin at the main yet wait for a later round
            if (heard_all && waiting.size() <= later.size() && regions.size() < kRowsPerCall)
            {
                break;
            }
        }

        if (!heard_all)
        {
            return Outcome::Silent;
        }

        if (everything)
        {
            keep_heard(database, fresh, true);
            talk.all_at = began;
        }

        talk.since = next_since;

        return Outcome::Heard;
    }

    // The main writes its own rows where those of the others are, they hear them there
    void write_own(Database &database)
    {
        while (true)
        {
            Batch batch = next_batch();

            if (batch.written.empty())
            {
                return;
            }

            write_rows(database, ansekai::site::settings()->node_name, batch.written);
            was_given(batch, {});
        }
    }
} // namespace

/**
 * The dollars an hour
 */
void ansekai::usage::member_store::configure(double value)
{
    dollars_an_hour = value;
}

/**
 * Is there a main to share over
 */
bool ansekai::usage::member_store::used()
{
    auto settings = ansekai::site::settings();

    return !ansekai::scylla::enabled() && !settings->node_name.empty() && !settings->member_private.empty();
}

/**
 * What a server signs
 */
std::string ansekai::usage::member_store::signed_text(const std::string &network, const std::string &account, const std::string &kind, const std::string &server, const std::string &body)
{
    return "usage\n" + network + "\n" + account + "\n" + kind + "\n" + server + "\n" + body;
}

/**
 * Keep what this server counted
 */
void ansekai::usage::member_store::tell(const std::string &account, const std::string &kind, json numbers)
{
    auto settings = ansekai::site::settings();
    std::string signer = settings->node_name + " " + settings->member_public;

    {
        std::scoped_lock lock(mutex);

        // What was signed under another name or with another key says nothing anymore
        if (signs_as != signer)
        {
            own.clear();
            waiting.clear();
            whole_until.reset();
            signs_as = signer;
        }

        if (kind == kTold)
        {
            std::string oldest = month_of(now_ms(), 1);

            whole_until = static_cast<int64_t>(ansekai::usage::shared::number(numbers, "until"));
            std::erase_if(own, [&oldest](const auto &row) { return row.first.second != kSaves && row.first.second < oldest; });
            std::erase_if(waiting, [](const Key &key) { return !own.contains(key); });
            return;
        }

        if (auto known = own.find({account, kind}); known != own.end() && known->second.numbers == numbers)
        {
            return;
        }
    }

    Own row = signed_row(account, kind, std::move(numbers));
    std::scoped_lock lock(mutex);

    own[{account, kind}] = std::move(row);
    waiting.insert({account, kind});
}

/**
 * What the other servers told
 */
std::vector<Row> ansekai::usage::member_store::rows_of(Database &database, const std::vector<std::string> &accounts, const std::string &kind, bool for_bill)
{
    std::vector<Row> found;

    if (ansekai::site::settings()->role != "node")
    {
        std::set<std::string> ids(accounts.begin(), accounts.end());

        for (const auto &row : database.query("SELECT t.account, t.server, t.body, t.signature, t.taken_at, t.most::text, t.good <> '{}' FROM "
                                              "(SELECT account, kind, server, body, signature, taken_at, most, good FROM usage_told WHERE account = ANY($1::uuid[]) AND kind = $2 UNION ALL "
                                              "SELECT account, kind, server, body, signature, taken_at, most, '{}' FROM usage_left l WHERE account = ANY($1::uuid[]) AND kind = $2 AND "
                                              "NOT EXISTS (SELECT 1 FROM usage_told n WHERE n.account = l.account AND n.kind = l.kind AND n.server = l.server)) t "
                                              "WHERE t.server <> $3 AND ($4 = 'bill' OR t.kind = 'saves' OR NOT EXISTS (SELECT 1 FROM billing_spans WHERE ended_at IS NULL) "
                                              "OR EXISTS (SELECT 1 FROM billing_servers b WHERE b.server = t.server AND b.counts_from IS NOT NULL))",
                                              {array_of(ids), kind, ansekai::site::settings()->node_name, for_bill ? "bill" : ""}))
        {
            auto &one = found.emplace_back(Row{*row[0], kind, *row[1], *row[2], *row[3], std::stoll(*row[4])});

            if (for_bill && *row[6] == "t")
            {
                one.at_most = ansekai::usage::use_from(ansekai::core::stored_json(*row[5]));
            }
            else if (!for_bill)
            {
                one.most = more_than_told(kind, *row[2], *row[5]);
            }
        }

        return found;
    }

    std::scoped_lock lock(mutex);

    for (const std::string &account : accounts)
    {
        if (auto rows = heard.find({account, kind}); rows != heard.end())
        {
            for (const auto &[server, row] : rows->second)
            {
                found.push_back({account, kind, server, row.body, row.signature, 0, row.most});
            }
        }
    }

    return found;
}

/**
 * Give and take
 */
Outcome ansekai::usage::member_store::round(Database &database)
{
    if (std::string main = main_of(database); !main.empty())
    {
        return talk_to(database, main);
    }

    if (ansekai::site::settings()->role == "node")
    {
        return Outcome::Silent;
    }

    write_own(database);

    return Outcome::Heard;
}

/**
 * What a node heard before it started again
 */
bool ansekai::usage::member_store::remember(Database &database)
{
    static bool done = false; // Only the thread that shares calls this

    if (done || ansekai::site::settings()->role != "node")
    {
        return false;
    }

    HeardRows known;

    for (const auto &row : database.query("SELECT account, kind, server, body, signature, told_at, most::text FROM usage_told WHERE server <> $1 AND kind <> 'told'", {ansekai::site::settings()->node_name}))
    {
        json most = ansekai::core::stored_json(*row[6]);

        known[{*row[0], *row[1]}][*row[2]] = {*row[3], *row[4], std::stoll(*row[5]), most.empty() ? std::nullopt : std::optional(ansekai::usage::use_from(most))};
    }

    std::scoped_lock lock(mutex);

    heard = std::move(known);
    done = true;

    return !heard.empty();
}

/**
 * What nobody needs anymore goes
 */
void ansekai::usage::member_store::look_after(Database &database)
{
    static Clock::time_point looked;

    if (ansekai::site::settings()->role == "main" && (looked == Clock::time_point{} || Clock::now() - looked >= kLookAfter))
    {
        tidy(database);
        looked = Clock::now();
    }
}

/**
 * What waits for the admin
 */
std::vector<Apart> ansekai::usage::member_store::apart(Database &database)
{
    std::vector<Apart> list;

    for (const auto &row : database.query("SELECT account, kind, server, dollars, body, since, heard FROM usage_apart WHERE decided IS NULL ORDER BY since, server, account, kind LIMIT 200"))
    {
        list.push_back(apart_from(row));
    }

    return list;
}

std::optional<Apart> ansekai::usage::member_store::apart(Database &database, const std::string &account, const std::string &kind, const std::string &server)
{
    auto rows = database.query("SELECT account, kind, server, dollars, body, since, heard FROM usage_apart WHERE account = $1 AND kind = $2 AND server = $3 AND decided IS NULL", {account, kind, server});

    return rows.empty() ? std::nullopt : std::optional(apart_from(rows.front()));
}

/**
 * What the admin decided
 */
std::optional<Decided> ansekai::usage::member_store::decide(Database &database, const std::string &account, const std::string &kind, const std::string &server, bool through)
{
    ansekai::db::line_up(database, "usage of " + server);

    auto rows = database.query("SELECT body, signature, told_at FROM usage_apart WHERE account = $1 AND kind = $2 AND server = $3 AND decided IS NULL", {account, kind, server});

    if (rows.empty())
    {
        return std::nullopt;
    }

    const auto &row = rows.front();
    Came told{account, kind, *row[0], *row[1], ansekai::core::stored_json(*row[0]), std::stoll(*row[2])};
    Decided decided{told.numbers, told.at};

    if (kind == kSaves)
    {
        database.query("UPDATE usage_apart SET decided = $4 WHERE account = $1 AND kind = $2 AND server = $3", {account, kind, server, through ? "through" : "away"});

        if (through)
        {
            write_rows(database, server, {{told, {}}});
        }

        return decided;
    }

    // The numbers of a month go on growing from what they are now. What is thrown away stands there too, its bill takes it without a price
    auto before = database.query("SELECT rate, most::text, thrown::text, good::text, used_until FROM usage_told WHERE account = $1 AND kind = $2 AND server = $3", {account, kind, server});
    Use numbers = ansekai::usage::use_from(told.numbers);
    int rate = before.empty() ? 1 : std::stoi(*before.front()[0]);
    Use most = before.empty() ? Use{} : ansekai::usage::use_from(ansekai::core::stored_json(*before.front()[1]));
    Thrown thrown = before.empty() ? Thrown{} : Thrown{ansekai::core::stored_json(*before.front()[2]), ansekai::core::stored_json(*before.front()[3])};

    if (thrown.taken_back(numbers))
    {
        most = ansekai::usage::use_from(thrown.good);
        thrown.numbers = json::object();
    }

    brake::Mark mark{.most = most.most(numbers), .used_until = now_ms(), .rate = std::min(rate * 2, 1024)};

    // Nothing of it was used, so it takes no time of the account either
    if (!through)
    {
        mark.used_until = before.empty() ? 0 : std::stoll(*before.front()[4]);
        mark.rate = rate;
        thrown = {ansekai::usage::use_json(numbers), ansekai::usage::use_json(most)};
    }

    write_rows(database, server, {{told, mark, thrown}});
    database.query("DELETE FROM usage_apart WHERE account = $1 AND kind = $2 AND server = $3", {account, kind, server});

    return decided;
}

/**
 * Add the route of the members
 */
void ansekai::usage::member_store::add_routes(Router &router)
{
    router.add("POST", kRoute, take, RouteMode::Blocking);
}
