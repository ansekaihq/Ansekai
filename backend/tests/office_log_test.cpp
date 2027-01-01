#include "ansekai/db/database.hpp"
#include "ansekai/office/keeper.hpp"
#include "ansekai/office/log.hpp"
#include "ansekai/office/tables.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <iostream>
#include <map>
#include <random>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

// The log of changes on a database of its own, with all migrations: `office_log_test <address> [seconds [seed]]`. The seconds are for the random part, where
// writers, cuts, restarts and migrations run beside each other and the lines have to give the tables in the end

namespace office = ansekai::office;
namespace keeper = ansekai::office::keeper;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Transaction;
using ansekai::office::Back;
using ansekai::office::Kept;
using ansekai::office::Table;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    constexpr std::chrono::seconds kLook(60);

    std::string address;

    std::string one(Database &database, const std::string &sql, const std::vector<ansekai::db::Value> &values = {})
    {
        auto rows = database.query(sql, values);

        return rows.empty() || !rows.front()[0] ? "" : *rows.front()[0];
    }

    // The log runs and every table has its shadow
    void bring_up(Database &database)
    {
        ANSEKAI_CHECK(keeper::arm(database).empty());

        if (!keeper::lengthen(database, kLook))
        {
            keeper::begin(database, kLook);
        }

        while (keeper::copy_one(database))
        {
        }

        for (const Table &table : office::tables())
        {
            ANSEKAI_CHECK(table.kept != Kept::Rows || one(database, "SELECT copied = mark FROM office.log_armed WHERE name = $1", {std::string(table.name)}) == "t");
        }
    }

    void start_again(Database &database)
    {
        keeper::end(database, "the test begins");
        ANSEKAI_CHECK(keeper::clear(database));
        keeper::begin(database, kLook);
        bring_up(database);
    }

    // How many rows of all tables aren't what the log says
    int64_t differing(Database &database, bool tell = true)
    {
        int64_t rows = 0;

        for (const Table &table : office::tables())
        {
            if (table.kept == Kept::Rows)
            {
                auto differ = keeper::compare(database, table);

                ANSEKAI_CHECK(differ.has_value());

                if (tell && *differ > 0)
                {
                    std::cerr << table.name << " differs in " << *differ << " rows" << std::endl;
                }

                rows += *differ;
            }
        }

        return rows;
    }

    std::string account(Database &database, const std::string &name)
    {
        return one(database, "INSERT INTO users (email, display_name, password_hash) VALUES ($1 || '@log.example', $1, 'hash of ' || $1) RETURNING id", {name});
    }

    // Every table and every column that could be a secret was thought about
    void the_list(Database &database)
    {
        std::map<std::string, std::vector<std::string>> there;

        for (const auto &row : database.query("SELECT c.relname, a.attname FROM pg_attribute a JOIN pg_class c ON c.oid = a.attrelid "
                                              "WHERE c.relnamespace = 'public'::regnamespace AND c.relkind = 'r' AND a.attnum > 0 AND NOT a.attisdropped"))
        {
            there[*row[0]].push_back(*row[1]);
        }

        std::set<std::string> named;

        for (const Table &table : office::tables())
        {
            ANSEKAI_CHECK(named.insert(std::string(table.name)).second);

            if (!there.contains(std::string(table.name)))
            {
                std::cerr << "there is no table " << table.name << " any more, take it off the list in office/tables.cpp" << std::endl;
                std::abort();
            }

            for (auto list : {table.key, table.apart, table.marked, table.fixed})
            {
                for (const std::string &word : office::words_of(list))
                {
                    if (!std::ranges::contains(there[std::string(table.name)], word))
                    {
                        std::cerr << table.name << " has no column " << word << ", look at office/tables.cpp" << std::endl;
                        std::abort();
                    }
                }
            }

            // Only what goes into the log can come back out of it, and a row that comes back needs a key
            ANSEKAI_CHECK(table.back == Back::No || table.kept != Kept::No);
            ANSEKAI_CHECK(table.kept == Kept::No || !table.key.empty());

            // The words of these aren't what they sound like: a key of a game that every client has, a key of a member that is public, the hash of a mailbox
            static const std::set<std::string> harmless = {"games.api_key", "site_settings.ticket_public", "network_members.member_key", "network_members.signs_keys", "network_removed.member_key",
                                                           "network_forgotten.member_key", "ready_blocked.to_key"};
            static const std::regex secret("pass|secret|token|hash|key|private|code|totp|admin_path|alerts");

            for (const std::string &column : table.kept == Kept::No ? std::vector<std::string>() : there[std::string(table.name)])
            {
                bool hidden = std::ranges::contains(office::words_of(table.marked), column) || std::ranges::contains(office::words_of(table.apart), column);
                std::string full = std::string(table.name) + "." + column;

                if (std::regex_search(column, secret) && !hidden && !harmless.contains(full))
                {
                    std::cerr << full << " looks like a secret and goes into the log as it is, say in office/tables.cpp what to do with it" << std::endl;
                    std::abort();
                }
            }
        }

        // Which server this is, and which life of it, never goes back to what it was: another machine could take itself for the server then
        for (const char *own : {"role", "node_name", "life", "member_private"})
        {
            ANSEKAI_CHECK(std::ranges::contains(office::words_of(office::table_named("site_settings")->apart), own));
        }

        for (const auto &[name, columns] : there)
        {
            if (!named.contains(name))
            {
                std::cerr << "the table " << name << " stands on no line of office/tables.cpp, say whose it is and what of it goes into the log" << std::endl;
                std::abort();
            }
        }
    }

    // What stands in a line, and what never does
    void lines(Database &database)
    {
        start_again(database);

        std::string id = account(database, "lines");

        database.query("INSERT INTO identities (provider, provider_user_id, user_id) VALUES ('google', 'google of lines', $1)", {id});
        database.query("INSERT INTO sessions (token_hash, user_id, expires_at) VALUES ('hash of a session', $1, now() + interval '1 day')", {id});
        database.query("UPDATE users SET display_name = 'Lines', password_hash = 'another hash' WHERE id = $1", {id});
        ANSEKAI_CHECK(keeper::number(database) == 4); // The account, its plan, the identity and the change

        auto change = json::parse(one(database, "SELECT jsonb_build_object('was', was, 'now', now)::text FROM office.log_lines WHERE name = 'users' AND op = 'u'"));

        ANSEKAI_CHECK(change["was"].size() == 2 && change["was"]["display_name"] == "lines" && change["now"]["display_name"] == "Lines");
        ANSEKAI_CHECK(change["now"]["password_hash"].get<std::string>().starts_with("sha256:"));

        // A save of a player and a wrong code change an account without a line, and so does a change that changes nothing
        database.query("UPDATE users SET storage_bytes = storage_bytes + 100, file_bytes = 7 WHERE id = $1", {id});
        database.query("UPDATE users SET second_factor_fails = 3, avatar = 'x' WHERE id = $1", {id});
        database.query("UPDATE users SET display_name = 'Lines' WHERE id = $1", {id});
        database.query("UPDATE docs SET title = title");
        ANSEKAI_CHECK(keeper::number(database) == 0);

        // A transaction that is taken back leaves none either
        {
            Transaction transaction(database);

            database.query("UPDATE users SET plan = 'live'");
        }

        ANSEKAI_CHECK(keeper::number(database) == 0);

        // An account goes with all that hangs on it, and only in that line its password hash is kept for its way back
        database.query("DELETE FROM users WHERE id = $1", {id});
        ANSEKAI_CHECK(keeper::number(database) == 3);
        ANSEKAI_CHECK(one(database, "SELECT kept ->> 'password_hash' FROM office.log_lines WHERE name = 'users' AND op = 'd'") == "another hash");
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_lines WHERE concat(key, was, now) ~ 'another hash|hash of'") == "0");
        ANSEKAI_CHECK(one(database, "SELECT count(DISTINCT step) FROM office.log_lines WHERE op = 'd'") == "1");
        ANSEKAI_CHECK(differing(database) == 0);

        // The chain goes from batch to batch, whoever has the same number and chain has the same lines before it
        auto head = office::log::head(database);

        ANSEKAI_CHECK(head && head.number == 1 && head.batch == std::stoll(one(database, "SELECT max(batch) FROM office.log_batches")) && head.chain.size() == 64);
        ANSEKAI_CHECK(one(database, "SELECT count(DISTINCT chain) = count(*) FROM office.log_batches") == "t");
        database.query("INSERT INTO office.log_fresh (name, op, key) VALUES ('nothing', 'i', '{}')");
        keeper::number(database);
        ANSEKAI_CHECK(office::log::head(database).batch == head.batch + 1 && office::log::head(database).chain != head.chain);
        keeper::end(database, "the test looks");
        ANSEKAI_CHECK(!office::log::head(database));
    }

    // Rows that are twice there, keys without a value, keys that change, everything emptied at once
    void odd_rows(Database &database)
    {
        start_again(database);

        std::string id = account(database, "odd");

        database.query("INSERT INTO plan_history (user_id, plan, since) SELECT $1, 'studio', '2026-12-01T00:00:00Z' FROM generate_series(1, 3)", {id});
        database.query("INSERT INTO ready_blocked (to_key, owner_id, reason) VALUES ('a', NULL, 'bounced'), ('a', $1, 'bounced'), ('b', NULL, 'bounced')", {id});
        database.query("UPDATE ready_blocked SET reason = 'invites' WHERE to_key = 'a'");
        database.query("UPDATE plan_history SET plan = 'live' WHERE user_id = $1", {id});
        database.query("INSERT INTO network_removed (name) VALUES ('one.example'), ('two.example')");
        database.query("UPDATE network_removed SET name = 'three.example' WHERE name = 'one.example'");

        // The same in a table whose rows come one at a time, like a main that gets another name
        database.query("INSERT INTO network_members (name, role, secret) VALUES ('one.example', 'main', 'a secret'), ('two.example', 'node', '')");
        keeper::number(database);
        database.query("UPDATE network_members SET name = 'renamed.example', region = 'Europe' WHERE name = 'one.example'");
        ANSEKAI_CHECK(keeper::number(database) == 2);
        ANSEKAI_CHECK(one(database, "SELECT string_agg(op || (key ->> 'name'), ' ' ORDER BY id) FROM (SELECT * FROM office.log_lines ORDER BY id DESC LIMIT 2) l") == "done.example irenamed.example");
        database.query("UPDATE network_members SET name = name || '.net'");
        database.query("DELETE FROM network_members WHERE name = 'renamed.example.net'");
        keeper::number(database);
        ANSEKAI_CHECK(one(database, "SELECT copied = mark FROM office.log_armed WHERE name = 'network_members'") == "t"); // Nothing looked missing on the way
        database.query("DELETE FROM network_members");
        database.query("INSERT INTO incidents (kind, title, body, region, started_at) SELECT 'notice', 'T\"' || i || E'\\n\\\\ \\u011f', '{\"a\": null}', '', '2026-12-31 14:05:10.123456+03' FROM generate_series(1, 5) i");
        database.query("UPDATE users SET notifications = '{\"a\": null, \"b\": [1, 2, {\"c\": \"d=e\"}]}', spend_rules = '{}' WHERE id = $1", {id});
        ANSEKAI_CHECK(differing(database) == 0);

        // The same row for a connection in another part of the world
        database.execute("SET timezone = 'Asia/Singapore'; SET datestyle = 'German'; SET extra_float_digits = 0; SET bytea_output = 'escape'");
        database.query("UPDATE incidents SET started_at = '2026-12-31 14:05:10.123456+03'");
        ANSEKAI_CHECK(differing(database) == 0);
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_lines WHERE name = 'incidents' AND op = 'u'") == "0");
        database.execute("RESET timezone; RESET datestyle; RESET extra_float_digits; RESET bytea_output");

        // One statement that takes a row away and makes it anew
        database.query("WITH gone AS (DELETE FROM network_removed WHERE name = 'two.example' RETURNING name) INSERT INTO network_removed (name, member_key) SELECT name, 'k' FROM gone");
        database.query("INSERT INTO network_removed (name, member_key) VALUES ('two.example', 'l'), ('four.example', 'm') ON CONFLICT (name) DO UPDATE SET member_key = EXCLUDED.member_key");
        ANSEKAI_CHECK(differing(database) == 0);

        // Emptied at once by mistake, each row stands in a line
        keeper::number(database);
        database.execute("TRUNCATE network_removed, ready_blocked");
        keeper::number(database);
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_lines l WHERE op = 'd' AND step = (SELECT step FROM office.log_lines ORDER BY id DESC LIMIT 1)") == "6");
        ANSEKAI_CHECK(differing(database) == 0);

        database.query("DELETE FROM users WHERE id = $1", {id});
        database.query("DELETE FROM incidents");
        ANSEKAI_CHECK(differing(database) == 0);
    }

    // Whatever happens to the log, an account is saved
    void never_in_the_way(Database &database)
    {
        start_again(database);

        // A table of the log is gone, a part of it is, one is held by somebody for long
        for (const auto &[harm, back] : std::vector<std::pair<std::string, std::string>>{
                 {"ALTER TABLE office.log_fresh RENAME TO log_elsewhere", "ALTER TABLE office.log_elsewhere RENAME TO log_fresh"},
                 {"ALTER TABLE office.log_word RENAME TO log_elsewhere", "ALTER TABLE office.log_elsewhere RENAME TO log_word"},
                 {"ALTER TABLE office.log_fresh ADD CONSTRAINT full_disk CHECK (name = '')  NOT VALID", "ALTER TABLE office.log_fresh DROP CONSTRAINT full_disk"},
                 {"ALTER TABLE users RENAME COLUMN status_reason TO reason", "ALTER TABLE users RENAME COLUMN reason TO status_reason"}})
        {
            ANSEKAI_CHECK(keeper::lost(database) == 0);
            database.execute(harm);

            std::string id = account(database, "harm");

            ANSEKAI_CHECK(!id.empty());
            database.query("UPDATE users SET display_name = 'Harm' WHERE id = $1", {id});
            database.query("DELETE FROM users WHERE id = $1", {id});
            database.execute(back);
            ANSEKAI_CHECK(keeper::lost(database) >= 3);
            // The place stands in the log for whoever looks for something of that time, and the chain goes on behind it
            ANSEKAI_CHECK(one(database, "SELECT away_since <= at AND lines >= 3 AND bytes = 0 FROM office.log_batches ORDER BY batch DESC LIMIT 1") == "t");
            ANSEKAI_CHECK(keeper::lost(database) == 0);
        }

        for (const char *table : {"office.log_fresh", "office.log_word"})
        {
            Database other(address);
            Transaction holds(other);

            other.execute(std::string("LOCK TABLE ") + table + " IN ACCESS EXCLUSIVE MODE");

            auto began = Clock::now();
            std::string id = account(database, "held");

            ANSEKAI_CHECK(!id.empty() && Clock::now() - began < std::chrono::seconds(3));
            database.query("DELETE FROM users WHERE id = $1", {id});
        }

        ANSEKAI_CHECK(keeper::lost(database) >= 2);

        // The account of a lost line is found by the compare, and the log goes on from there
        keeper::number(database);
        database.execute("ALTER TABLE office.log_fresh RENAME TO log_elsewhere");

        std::string id = account(database, "lost");

        database.execute("ALTER TABLE office.log_elsewhere RENAME TO log_fresh");
        ANSEKAI_CHECK(differing(database, false) == 2); // It and its plan
        ANSEKAI_CHECK(differing(database) == 0);
        database.query("DELETE FROM users WHERE id = $1", {id});
        ANSEKAI_CHECK(differing(database) == 0);
        keeper::lost(database);
    }

    // Nobody takes the lines away: an older release came back, the server is off. The triggers stop by themselves
    void nobody_there(Database &database)
    {
        start_again(database);
        database.execute("UPDATE office.log_word SET until = clock_timestamp() - interval '1 second', seen_at = now() - interval '1 minute'");

        std::string id = account(database, "nobody");

        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_fresh") == "0");
        ANSEKAI_CHECK(!keeper::lengthen(database, kLook));

        // Back again it knows that it missed something, and says so in the log itself
        keeper::begin(database, kLook);
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_armed WHERE copied <> ''") == "0");
        ANSEKAI_CHECK(one(database, "SELECT away_since < at - interval '50 seconds' FROM office.log_batches ORDER BY batch DESC LIMIT 1") == "t");
        bring_up(database);
        database.query("DELETE FROM users WHERE id = $1", {id});
        ANSEKAI_CHECK(differing(database) == 0);

        // A database out of a backup has the triggers and no rows of the log
        keeper::end(database, "");
        ANSEKAI_CHECK(keeper::clear(database));
        database.execute("DELETE FROM office.log_word; DELETE FROM office.log_batches; DELETE FROM office.log_armed");
        id = account(database, "restored");
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_fresh") == "0" && keeper::lost(database) == 0);
        ANSEKAI_CHECK(!office::log::head(database));
        ANSEKAI_CHECK(!keeper::copy_one(database));
        bring_up(database);
        database.query("DELETE FROM users WHERE id = $1", {id});
        ANSEKAI_CHECK(differing(database) == 0);

        // A server that keeps no log has no trigger left
        ANSEKAI_CHECK(keeper::end(database, "a reason") && !keeper::end(database, "a reason") && keeper::begin(database, kLook));
        keeper::end(database, "");
        ANSEKAI_CHECK(!keeper::begin(database, kLook)); // It was put away without one, nobody hears that it is back
        keeper::end(database, "");
        ANSEKAI_CHECK(keeper::clear(database));
        ANSEKAI_CHECK(keeper::disarm(database));
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM pg_trigger WHERE tgname LIKE 'office%'") == "0");
        ANSEKAI_CHECK(keeper::disarm(database));
    }

    // Somebody past the log, and one who waits with a transaction from before it
    void past_the_log(Database &database)
    {
        start_again(database);

        std::string id = account(database, "past");

        keeper::number(database);
        database.execute("SET session_replication_role = 'replica'");
        database.query("UPDATE users SET plan = 'live' WHERE id = $1", {id});
        database.execute("RESET session_replication_role");
        keeper::missed(database);
        ANSEKAI_CHECK(differing(database, false) == 1);
        ANSEKAI_CHECK(differing(database) == 0);
        ANSEKAI_CHECK((keeper::missed(database) == std::map<std::string, int64_t>{{"users", 1}}) && keeper::missed(database).empty());

        // A row that isn't what its lines said is noticed when it goes
        database.execute("SET session_replication_role = 'replica'");
        database.query("UPDATE users SET plan = 'solo' WHERE id = $1", {id});
        database.execute("RESET session_replication_role");
        database.query("DELETE FROM users WHERE id = $1", {id});
        keeper::number(database);
        ANSEKAI_CHECK(one(database, "SELECT copied FROM office.log_armed WHERE name = 'users'").empty());
        ANSEKAI_CHECK((keeper::missed(database) == std::map<std::string, int64_t>{{"users", 1}}));
        bring_up(database);
        ANSEKAI_CHECK(differing(database) == 0);

        // Switched off by hand, the next look switches them on and reads the table anew
        database.execute("ALTER TABLE users DISABLE TRIGGER ALL");
        id = account(database, "off");
        bring_up(database);
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM pg_trigger WHERE tgrelid = 'users'::regclass AND tgenabled = 'D' AND tgname LIKE 'office%'") == "0");
        database.execute("ALTER TABLE users ENABLE TRIGGER ALL");
        database.query("DELETE FROM users WHERE id = $1", {id});
        ANSEKAI_CHECK(differing(database) == 0);

        // A transaction that wrote before the log began and is saved after it: that table gets no shadow until it is gone
        keeper::end(database, "");
        ANSEKAI_CHECK(keeper::clear(database));

        Database other(address);

        {
            Transaction transaction(other);

            other.query("INSERT INTO network_removed (name) VALUES ('early.example')");
            keeper::begin(database, kLook);

            while (keeper::copy_one(database))
            {
            }

            ANSEKAI_CHECK(one(database, "SELECT string_agg(name, ' ') FROM office.log_armed WHERE copied = '' AND name NOT IN ('overage_use', 'billing_servers', 'billing_spans')") == "network_removed");
            transaction.commit();
        }

        bring_up(database);
        ANSEKAI_CHECK(differing(database) == 0);

        // Two servers on one database: one numbers, the other goes on without waiting
        {
            Transaction transaction(other);

            other.query("SELECT pg_advisory_xact_lock(7262342)");
            database.query("DELETE FROM network_removed");
            ANSEKAI_CHECK(!keeper::number(database));
        }

        ANSEKAI_CHECK(keeper::number(database) == 1);
    }

    // Tables that get other columns, by a migration and by hand
    void migrations(Database &database)
    {
        start_again(database);

        std::string id = account(database, "before");

        {
            Transaction transaction(database);

            keeper::step_aside(database);
            database.execute("ALTER TABLE users ADD COLUMN favorite TEXT NOT NULL DEFAULT 'red', DROP COLUMN status_reason, ALTER COLUMN display_name TYPE VARCHAR(200)");
            database.execute("ALTER TABLE docs ADD COLUMN summary TEXT; ALTER TABLE docs RENAME COLUMN position TO place");
            keeper::follow_migration(database);
            transaction.commit();
        }

        // Somebody writes before the server looked again: the new columns are in the lines already
        database.query("UPDATE docs SET summary = 'short', place = place + 1 WHERE slug = 'introduction'");
        database.query("UPDATE users SET favorite = 'blue' WHERE id = $1", {id});
        keeper::number(database);
        ANSEKAI_CHECK(one(database, "SELECT (now ->> 'summary') || (now ? 'place') FROM office.log_lines WHERE name = 'docs' ORDER BY id DESC LIMIT 1") == "shorttrue");
        ANSEKAI_CHECK(one(database, "SELECT now ->> 'favorite' FROM office.log_lines WHERE name = 'users' ORDER BY id DESC LIMIT 1") == "blue");
        ANSEKAI_CHECK(keeper::lost(database) == 0);
        bring_up(database);
        ANSEKAI_CHECK(differing(database) == 0);

        // And back, by hand and past everybody
        database.execute("DROP TRIGGER office_log_update ON users");
        database.execute("ALTER TABLE users DROP COLUMN favorite, ADD COLUMN status_reason TEXT NOT NULL DEFAULT '', ALTER COLUMN display_name TYPE TEXT");
        database.execute("ALTER TABLE docs DROP COLUMN summary; ALTER TABLE docs RENAME COLUMN place TO position");
        database.query("UPDATE docs SET position = position + 1");
        database.query("UPDATE docs SET position = position - 1 WHERE slug = 'introduction'");
        ANSEKAI_CHECK(keeper::lost(database) == 2);
        database.query("DELETE FROM users WHERE id = $1", {id});
        bring_up(database);
        ANSEKAI_CHECK(differing(database) == 0);
        keeper::lost(database);
    }

    // One row changed all day fills the log only with itself, and old lines go
    void too_much(Database &database)
    {
        start_again(database);

        std::string id = account(database, "flood");
        std::string quiet = account(database, "quiet");

        database.query("UPDATE users SET plan = 'studio' WHERE id = $1", {quiet});
        keeper::number(database);

        for (int round = 0; round < 30; round++)
        {
            Transaction transaction(database);

            for (int change = 0; change < 100; change++)
            {
                database.query("UPDATE users SET display_name = md5($2) || md5($2) WHERE id = $1", {id, std::to_string(round * 100 + change)});
            }

            transaction.commit();
            keeper::number(database);
        }

        int64_t bytes = std::stoll(one(database, "SELECT sum(bytes) FROM office.log_batches"));
        auto room = keeper::sweep(database, bytes * 2 - 2);

        ANSEKAI_CHECK(room.shortened && room.most == "users" && room.bytes > 0);
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_lines WHERE key ->> 'id' = $1", {id}) == "100");
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_lines WHERE key ->> 'id' = $1", {quiet}) == "2");
        ANSEKAI_CHECK(one(database, "SELECT sum(bytes) < 100 * 700 FROM office.log_batches") == "t");
        ANSEKAI_CHECK(!keeper::sweep(database, bytes * 2 - 2).shortened);

        // The room of many lines at once is given back when they have their numbers
        database.query("INSERT INTO office.log_fresh (name, op, key, now) SELECT 'nothing', 'i', '{}', jsonb_build_object('a', repeat(md5(i::text), 30)) FROM generate_series(1, 20000) i");
        keeper::number(database);
        ANSEKAI_CHECK(std::stoll(one(database, "SELECT pg_relation_size('office.log_fresh')")) > 8 * 1024 * 1024);
        keeper::sweep(database, bytes * 100);
        ANSEKAI_CHECK(std::stoll(one(database, "SELECT pg_relation_size('office.log_fresh')")) < 1024 * 1024);
        database.query("DELETE FROM office.log_lines WHERE name = 'nothing'");
        database.query("DELETE FROM office.log_batches WHERE batch = (SELECT max(batch) FROM office.log_batches)");

        // Still too many, so the oldest go and the newest batch always stays
        room = keeper::sweep(database, 10000);
        ANSEKAI_CHECK(room.shortened && one(database, "SELECT sum(bytes) <= 4000 OR count(*) = 1 FROM office.log_batches") == "t");
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_lines WHERE key ->> 'id' = $1", {quiet}) == "0");
        ANSEKAI_CHECK(one(database, "SELECT count(*) = 0 FROM office.log_lines l WHERE NOT EXISTS (SELECT FROM office.log_batches b WHERE b.batch = l.batch)") == "t");

        // Seven days, and the shadow doesn't need the lines
        database.query("UPDATE office.log_batches SET at = at - interval '8 days'");
        database.query("DELETE FROM users WHERE id = ANY(ARRAY[$1, $2]::uuid[])", {id, quiet});
        keeper::number(database);
        ANSEKAI_CHECK(!keeper::sweep(database, bytes).shortened && one(database, "SELECT count(*) FROM office.log_batches") == "1");
        ANSEKAI_CHECK(one(database, "SELECT bool_and(op = 'd') FROM office.log_lines") == "t");
        ANSEKAI_CHECK(differing(database) == 0);
    }

    // The random part: a model of the tables made of nothing but the lines
    class Model
    {
    public:
        // The rows of the tables as they are now, with the columns the log has
        static std::map<std::string, std::multiset<std::string>> read(Database &database)
        {
            std::map<std::string, std::multiset<std::string>> all;

            for (const Table &table : office::tables())
            {
                if (table.kept == Kept::Rows)
                {
                    for (const auto &row : database.query(std::format("SELECT to_jsonb(x)::text FROM public.{} r CROSS JOIN LATERAL (SELECT {}) x", table.name,
                                                                      office::row_of(table, columns_of(database, table), "r"))))
                    {
                        all[std::string(table.name)].insert(json::parse(*row[0]).dump());
                    }
                }
            }

            return all;
        }

        void start(Database &database)
        {
            rows_.clear();

            for (const Table &table : office::tables())
            {
                if (table.kept == Kept::Rows)
                {
                    for (const auto &row : database.query(std::format("SELECT {}::text, to_jsonb(x)::text FROM public.{} r CROSS JOIN LATERAL (SELECT {}) x", office::key_of(table, "x"), table.name,
                                                                      office::row_of(table, columns_of(database, table), "r"))))
                    {
                        rows_[{std::string(table.name), *row[0]}].push_back(json::parse(*row[1]));
                    }
                }
            }
        }

        // Play every line on it, strictly: a row that comes, goes or changes has to be there as the line says
        void play(Database &database)
        {
            for (const auto &line : database.query("SELECT name, op, key::text, COALESCE(was::text, ''), COALESCE(now::text, '') FROM office.log_lines ORDER BY id", {}, std::chrono::minutes(2)))
            {
                auto &here = rows_[{*line[0], *line[2]}];

                if (*line[1] == "i")
                {
                    here.push_back(json::parse(*line[4]));
                }
                else if (*line[1] == "d")
                {
                    auto found = std::ranges::find(here, json::parse(*line[3]));

                    ANSEKAI_CHECK(found != here.end());
                    here.erase(found);
                }
                else
                {
                    json was = json::parse(*line[3]);
                    json now = json::parse(*line[4]);

                    ANSEKAI_CHECK(here.size() == 1);

                    for (const auto &[column, value] : now.items())
                    {
                        ANSEKAI_CHECK(here.front().at(column) == was.at(column));
                        here.front()[column] = value;
                    }
                }
            }
        }

        std::map<std::string, std::multiset<std::string>> tables() const
        {
            std::map<std::string, std::multiset<std::string>> all;

            for (const auto &[place, rows] : rows_)
            {
                for (const json &row : rows)
                {
                    all[place.first].insert(row.dump());
                }
            }

            return all;
        }

    private:
        static std::vector<office::Column> columns_of(Database &database, const Table &table)
        {
            std::vector<office::Column> columns;

            for (const auto &row : database.query("SELECT attname, format_type(atttypid, NULL) FROM pg_attribute WHERE attrelid = ('public.' || $1)::regclass AND attnum > 0 AND NOT attisdropped ORDER BY attnum",
                                                  {std::string(table.name)}))
            {
                columns.push_back({*row[0], *row[1]});
            }

            return office::kept_columns(table, columns);
        }

        std::map<std::pair<std::string, std::string>, std::vector<json>> rows_;
    };

    // One of what a main does all day, with the mistakes a person makes in between
    void something(Database &database, std::mt19937 &random)
    {
        auto pick = [&](int below) { return static_cast<int>(random() % static_cast<unsigned>(below)); };
        std::string name = "soak" + std::to_string(random());
        std::string anybody = "(SELECT id FROM users WHERE email LIKE 'soak%' ORDER BY hashtextextended(id::text, " + std::to_string(pick(1000)) + ") LIMIT 1)";

        switch (pick(19))
        {
        case 0:
        case 1:
        case 2:
            account(database, name);
            break;
        case 3:
            database.query("INSERT INTO games (owner_id, name, api_key) SELECT id, $1, $1 FROM users WHERE id = " + anybody, {name});
            break;
        case 4:
            database.query("UPDATE users SET plan = (ARRAY['solo', 'studio', 'live'])[$1::int], account_revision = account_revision + 1 WHERE id = " + anybody, {std::to_string(pick(3) + 1)});
            break;
        case 5:
            database.query("UPDATE users SET storage_bytes = storage_bytes + 1, display_name = $1 WHERE id = " + anybody, {name});
            break;
        case 6:
            database.query("DELETE FROM users WHERE id = " + anybody);
            break;
        case 7:
            database.query("INSERT INTO balance_entries (user_id, environment, kind, cents, source) SELECT id, 'sandbox', 'gift', 100, $1 FROM users WHERE id = " + anybody, {name});
            break;
        case 8:
            database.query("UPDATE games SET name = $1 || left(id::text, 8), sdks = '{web}' WHERE owner_id = " + anybody, {name});
            break;
        case 9:
            database.query("INSERT INTO identities (provider, provider_user_id, user_id) SELECT 'google', $1, id FROM users WHERE id = " + anybody, {name});
            break;
        case 10:
            database.query("INSERT INTO ready_blocked (to_key, owner_id, reason) VALUES ($1, NULL, 'bounced') ON CONFLICT (to_key, owner_id, reason) DO UPDATE SET until = now()", {std::to_string(pick(20))});
            break;
        case 11:
            database.query("DELETE FROM ready_blocked WHERE to_key = $1", {std::to_string(pick(20))});
            break;
        case 12:
            database.query("UPDATE docs SET body = body || $1 WHERE id = (SELECT id FROM docs ORDER BY slug OFFSET $2 LIMIT 1)", {name, std::to_string(pick(20))});
            break;
        case 13:
            database.query("UPDATE site_settings SET status_checked_at = now(), payments_note = $1", {name});
            break;
        case 14:
            // Everybody at once, like a wrong UPDATE without its WHERE. It stands in the way of all others, so not often
            database.query("UPDATE users SET overage_limit_cents = $1 WHERE email LIKE 'soak%' AND $2::int = 0", {std::to_string(pick(5)), std::to_string(pick(20))});
            break;
        case 16:
            database.query("INSERT INTO network_members (name, role, region) VALUES ($1, 'node', 'x') ON CONFLICT (name) DO UPDATE SET region = $2", {"soak" + std::to_string(pick(10)), name});
            break;
        case 17:
            database.query("UPDATE network_members SET name = $1, status = 'alive' WHERE name = $2", {"soak" + std::to_string(pick(10)), "soak" + std::to_string(pick(10))});
            break;
        case 15:
            database.query("INSERT INTO incidents (kind, title, body, region, started_at) VALUES ('notice', $1, $1, '', now())", {name});
            break;
        default:
            database.query("DELETE FROM incidents WHERE title LIKE 'soak%' AND id IN (SELECT id FROM incidents LIMIT 3)");
        }
    }

    void soak(Database &database, std::chrono::seconds how_long, unsigned seed)
    {
        std::cout << "soak for " << how_long.count() << " s, seed " << seed << std::endl;
        start_again(database);
        keeper::missed(database);

        // From here on nothing but lines
        Model model;

        model.start(database);
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM office.log_lines") == "0" && one(database, "SELECT count(*) FROM office.log_fresh") == "0");

        std::atomic<bool> over = false;
        std::atomic<int64_t> saved = 0;
        std::atomic<int64_t> broken = 0;
        std::vector<std::thread> threads;

        // Writers, some with long transactions and some that change their mind
        for (unsigned writer = 0; writer < 8; writer++)
        {
            threads.emplace_back([&, writer]
            {
                std::mt19937 random(seed * 100 + writer);

                while (!over)
                {
                    try
                    {
                        Database &mine = ansekai::db::thread_connection();
                        Transaction transaction(mine);

                        for (unsigned step = random() % 5 + 1; step > 0; step--)
                        {
                            try
                            {
                                Transaction inner(mine);

                                something(mine, random);

                                if (random() % 8 != 0)
                                {
                                    inner.commit();
                                }
                            }
                            catch (const DatabaseError &error)
                            {
                                if (error.unavailable() || error.deadlock() || error.state().starts_with("57P"))
                                {
                                    throw;
                                }
                            }

                            if (random() % 200 == 0)
                            {
                                std::this_thread::sleep_for(std::chrono::milliseconds(random() % 500));
                            }
                        }

                        if (random() % 10 != 0)
                        {
                            transaction.commit();
                            saved++;
                        }
                    }
                    catch (const DatabaseError &)
                    {
                        broken++;
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    }
                }
            });
        }

        // The server that numbers, on a connection that breaks like the others, and that is off for a moment now and then
        threads.emplace_back([&]
        {
            std::mt19937 random(seed * 100 + 50);

            while (!over)
            {
                try
                {
                    Database &mine = ansekai::db::thread_connection();

                    // An hour without a server wouldn't be one of the short ones, the triggers write for ten looks
                    keeper::lengthen(mine, kLook);
                    keeper::number(mine);
                    keeper::copy_one(mine);

                    if (random() % 40 == 0)
                    {
                        keeper::arm(mine);
                    }

                    if (random() % 60 == 0)
                    {
                        const auto &tables = office::tables();
                        const Table &table = tables[random() % tables.size()];

                        ANSEKAI_CHECK(table.kept != Kept::Rows || keeper::compare(mine, table).value_or(0) == 0);
                    }

                    std::this_thread::sleep_for(std::chrono::milliseconds(random() % 30 == 0 ? 700 : 20));
                }
                catch (const DatabaseError &)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
            }
        });

        // Somebody who cuts connections in the middle of whatever they do
        std::mt19937 random(seed);
        auto ending = Clock::now() + how_long;
        int cuts = 0;

        while (Clock::now() < ending)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100 + random() % 400));
            cuts += static_cast<int>(database.query("SELECT pg_terminate_backend(pid) FROM pg_stat_activity WHERE datname = current_database() AND pid <> pg_backend_pid() "
                                                    "AND application_name = '' ORDER BY random() LIMIT $1",
                                                    {std::to_string(random() % 3)})
                                         .size());
        }

        over = true;

        for (std::thread &thread : threads)
        {
            thread.join();
        }

        while (keeper::number(database) != 0)
        {
        }

        ANSEKAI_CHECK(keeper::lost(database) == 0);
        ANSEKAI_CHECK(differing(database) == 0);
        ANSEKAI_CHECK(keeper::missed(database).empty());
        model.play(database);
        ANSEKAI_CHECK(model.tables() == Model::read(database));

        // The chain over all of it, reckoned again from the lines
        ANSEKAI_CHECK(one(database, "SELECT count(*) FROM (SELECT b.batch, b.lines, b.chain, b.number, lag(b.chain) OVER (ORDER BY b.batch) AS before, "
                                    "(SELECT string_agg(l.mark, ''::bytea ORDER BY l.id) FROM office.log_lines l WHERE l.batch = b.batch) AS marks FROM office.log_batches b) c "
                                    "WHERE before IS NOT NULL AND lines > 0 AND chain <> encode(sha256(convert_to(before || ' ' || number || ' ' || batch || E'\\n', 'UTF8') || marks), 'hex')") == "0");
        std::cout << saved << " transactions saved, " << broken << " broken, " << cuts << " connections cut, " << one(database, "SELECT count(*) FROM office.log_lines") << " lines in "
                  << one(database, "SELECT count(*) FROM office.log_batches") << " batches" << std::endl;

        // Off and on in the middle of writes: after each time all of it is right again
        over = false;

        std::thread writer([&]
        {
            std::mt19937 dice(seed + 7);

            while (!over)
            {
                try
                {
                    something(ansekai::db::thread_connection(), dice);
                }
                catch (const DatabaseError &)
                {
                }
            }
        });

        for (int round = 0; round < 6; round++)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));

            if (round % 2 == 0)
            {
                keeper::end(database, "the test");
                ANSEKAI_CHECK(round % 4 != 0 || keeper::clear(database));
            }
            else
            {
                database.execute("UPDATE office.log_word SET until = clock_timestamp()");
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            ANSEKAI_CHECK(!keeper::lengthen(database, kLook));
            keeper::begin(database, kLook);

            while (one(database, "SELECT count(*) FROM office.log_armed WHERE copied = mark") != std::to_string(std::ranges::count(office::tables(), Kept::Rows, &Table::kept)))
            {
                keeper::copy_one(database);
            }

            ANSEKAI_CHECK(differing(database) == 0);
        }

        over = true;
        writer.join();
        ANSEKAI_CHECK(differing(database) == 0);

        database.query("DELETE FROM users WHERE email LIKE 'soak%'");
        database.query("DELETE FROM incidents WHERE title LIKE 'soak%'; ");
        database.query("DELETE FROM ready_blocked");
        database.query("DELETE FROM network_members");
        ANSEKAI_CHECK(differing(database) == 0);
    }
} // namespace

int main(int argc, char **argv)
{
    // Alone it has no database, e2e/office_log.py gives it one
    if (argc < 2)
    {
        std::cout << "skipped, it needs the address of a database with all migrations" << std::endl;
        return 0;
    }

    address = argv[1];
    ansekai::db::configure(address, std::chrono::seconds(30));

    Database &database = ansekai::db::thread_connection();

    database.execute("SET jit = off"); // The tables are read whole here again and again, it only makes that slower

    the_list(database);
    lines(database);
    odd_rows(database);
    never_in_the_way(database);
    nobody_there(database);
    past_the_log(database);
    migrations(database);
    too_much(database);
    soak(database, std::chrono::seconds(argc > 2 ? std::atoi(argv[2]) : 10), argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 1);

    std::cout << "ok" << std::endl;

    return 0;
}
