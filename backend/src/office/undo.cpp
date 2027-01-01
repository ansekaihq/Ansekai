#include "ansekai/office/log.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/office/tables.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Row;
using ansekai::db::Rows;
using ansekai::db::Transaction;
using ansekai::db::Value;
using ansekai::office::Back;
using ansekai::office::Column;
using ansekai::office::Table;

/**
 * Constants
 */
constexpr std::chrono::milliseconds kStatement(10 * 60 * 1000); // Somebody sits in front of it and waits
constexpr std::chrono::milliseconds kAnswer(kStatement + std::chrono::seconds(20));
constexpr std::size_t kShown = 50;      // Rows on the screen of those that went together, the others are counted
constexpr std::size_t kShownValue = 100; // Letters of a value
constexpr int kStepsShown = 20;

// Every line, also those of the last second that wait for their number
#define ANSEKAI_LINES                                                                              \
    "(SELECT id, at, step, name, op, key, was, now, kept FROM office.log_lines UNION ALL "        \
    "SELECT id, at, step, name, op, key, was, now, kept FROM office.log_fresh)"

#define ANSEKAI_MOMENT(moment) "to_char(" moment " AT TIME ZONE 'UTC', 'YYYY-MM-DD HH24:MI:SS')"

namespace
{
    // Nothing here gives up before PostgreSQL does
    Rows ask(Database &database, const std::string &sql, const std::vector<Value> &values = {})
    {
        return database.query(sql, values, kAnswer);
    }

    struct Asked
    {
        const Table *table = nullptr;
        std::string from;
        std::string until;              // Empty is now
        std::vector<std::string> named; // Values of --key
    };

    // One row and what happens to it
    struct Change
    {
        std::string key;  // JSON
        std::string to;   // JSON of the columns it gets, the whole row when it is gone
        std::string from; // JSON of what those columns are now, empty for a row that is gone
        std::string kept; // JSON of the hashes that come back with the row
        std::string way;  // The transactions it changed in, for each column it gets. A mistake is the same for all of its rows
    };

    struct Plan
    {
        std::vector<Change> back;
        std::vector<Change> changed;
        std::vector<std::string> left; // Rows that stay as they are, and why
        std::vector<std::string> steps; // The transactions the rows went in
        int64_t came = 0;  // Rows that are new since
        int64_t again = 0; // Rows that went and are there again
    };

    // Text out of the database for a terminal. Whoever wrote a name into it could draw over the screen of root otherwise: control characters go, and so do
    // the marks that turn the direction of the text around
    std::string shown(std::string_view text)
    {
        std::string clean;

        for (std::size_t index = 0; index < text.size();)
        {
            auto letter = static_cast<unsigned char>(text[index]);
            std::size_t size = letter < 0x80 ? 1 : letter >= 0xf0 ? 4 : letter >= 0xe0 ? 3 : 2;
            std::string_view part = text.substr(index, size);
            uint32_t code = letter;

            if (size > 1)
            {
                code = letter & (0x7f >> size);

                for (char next : part.substr(1))
                {
                    code = code << 6 | (static_cast<unsigned char>(next) & 0x3f);
                }
            }

            bool control = code < 0x20 || (code >= 0x7f && code < 0xa0);
            bool turns = code == 0x200e || code == 0x200f || (code >= 0x2028 && code <= 0x202e) || (code >= 0x2066 && code <= 0x2069);

            clean += control || turns ? std::string(control && code == '\n' ? "\n" : "?") : std::string(part);
            index += size;
        }

        return clean;
    }

    // The same on one line, and not longer than fits
    std::string shown_value(std::string_view text)
    {
        std::string clean = shown(text);

        std::ranges::replace(clean, '\n', ' ');

        if (clean.size() > kShownValue)
        {
            std::size_t end = kShownValue;

            while (end > 0 && (static_cast<unsigned char>(clean[end]) & 0xc0) == 0x80)
            {
                end--;
            }

            clean = clean.substr(0, end) + "...";
        }

        return clean;
    }

    int help()
    {
        std::cout << "ansekai --undo <table>                                 what happened to a table lately\n"
                     "ansekai --undo <table> <from> [<until>] [--key <value>] takes back what went or changed between two moments, after a yes.\n"
                     "                                                       A moment is like \"2026-12-31 14:05:10\", in UTC, or with +03 behind it\n"
                     "                                                       --key takes only rows with this value in one of their columns, it may come more than once\n"
                     "\n"
                     "tables: ";

        for (const Table &table : ansekai::office::tables())
        {
            std::cout << (table.back == Back::No ? "" : std::string(table.name) + " ");
        }

        std::cout << std::endl;

        return 2;
    }

    // Why a row of a table never comes back, as SQL over its line `l`. NULL lets it
    std::string refusal(const Table &table)
    {
        // Its owner deleted the game
        if (table.name == "games")
        {
            return "CASE WHEN l.was ->> 'deleted_at' IS NOT NULL THEN 'its owner deleted it' END";
        }

        // A charge that never went through is made anew from what was used, one that comes back beside it would charge the card twice
        if (table.name == "overage_charges")
        {
            return "CASE WHEN l.was ->> 'status' = 'unsure' THEN 'nobody knows whether it was paid, look for it at Paddle' "
                   "WHEN l.was ->> 'status' <> 'charged' THEN 'it was never paid, the server charges what is open by itself' END";
        }

        // The server would hand it out once more
        if (table.name == "jam_gifts")
        {
            return "CASE WHEN l.was ->> 'done_at' IS NULL AND l.was ->> 'cancelled_at' IS NULL THEN 'it was still being handed out' END";
        }

        // An account that went alone is most of the time one whose owner wanted that
        if (table.name == "users")
        {
            return "CASE WHEN cardinality($4::text[]) = 0 AND l.step IN (SELECT o.step FROM " ANSEKAI_LINES " o WHERE o.name = 'users' AND o.op = 'd' GROUP BY o.step HAVING count(DISTINCT o.key) = 1) "
                   "THEN 'it went alone, maybe because its owner closed it. Name it with --key when not' END";
        }

        return "NULL::text";
    }

    std::vector<Column> columns_now(Database &database, const Table &table)
    {
        std::vector<Column> columns;

        for (const Row &row : ask(database, "SELECT attname, format_type(atttypid, NULL) FROM pg_attribute WHERE attrelid = to_regclass('public.' || quote_ident($1)) "
                                             "AND attnum > 0 AND NOT attisdropped AND attgenerated = '' ORDER BY attnum",
                                             {std::string(table.name)}))
        {
            columns.push_back({*row[0], *row[1]});
        }

        return kept_columns(table, columns);
    }

    // An array for PostgreSQL out of texts, whatever is in them
    std::string array_of(const std::vector<std::string> &texts)
    {
        std::string array = "{";

        for (const std::string &text : texts)
        {
            array += array.size() > 1 ? ",\"" : "\"";

            for (char letter : text)
            {
                array += letter == '"' || letter == '\\' ? std::string("\\") + letter : std::string(1, letter);
            }

            array += '"';
        }

        return array + "}";
    }

    // What happens when the time between two moments is taken back. A row is only touched when nothing else happened to it since
    Plan plan_of(Database &database, const Asked &asked, const std::vector<Column> &columns)
    {
        const Table &table = *asked.table;
        Plan plan;

        std::vector<Value> values = {std::string(table.name), asked.from, asked.until.empty() ? Value() : Value(asked.until), array_of(asked.named)};
        std::string now = std::format("(SELECT {} AS key, to_jsonb(x) AS row FROM public.{} r CROSS JOIN LATERAL (SELECT {}) x)", key_of(table, "x"), ansekai::office::quoted(table.name), row_of(table, columns, "r"));
        std::string between = "SELECT l.* FROM " ANSEKAI_LINES " l WHERE l.name = $1 AND l.at >= $2::timestamptz AND l.at <= COALESCE($3::timestamptz, 'infinity')";

        // All lines of a row that is named, whether the value stands in one of them or in the row as it is now
        std::string lines = "SELECT * FROM (" + between + ") l WHERE cardinality($4::text[]) = 0 OR l.key IN (SELECT m.key FROM (" + between + ") m WHERE EXISTS (SELECT FROM "
                            "(SELECT value FROM jsonb_each_text(m.was) UNION ALL SELECT value FROM jsonb_each_text(m.now) UNION ALL SELECT value FROM jsonb_each_text(m.key)) v WHERE v.value = ANY($4::text[]))) "
                            "OR l.key IN (SELECT t.key FROM " + now + " t WHERE EXISTS (SELECT FROM jsonb_each_text(t.row) v WHERE v.value = ANY($4::text[])))";

        // Rows whose last line in that time says that they went, as they were right then: what changed before that was no mistake as far as anybody knows
        for (const Row &row : ask(database, "WITH l AS (SELECT DISTINCT ON (key) * FROM (" + lines + ") w ORDER BY key, id DESC) "
                                             "SELECT l.key::text, l.was::text, COALESCE(l.kept::text, ''), l.step::text, CASE WHEN n.key IS NOT NULL THEN 'it is there again' "
                                             "WHEN z.last > l.id THEN 'it came back and went once more since' ELSE " + refusal(table) + " END FROM l LEFT JOIN " + now + " n ON n.key = l.key "
                                             "JOIN (SELECT key, max(id) AS last FROM " ANSEKAI_LINES " o WHERE o.name = $1 GROUP BY key) z ON z.key = l.key WHERE l.op = 'd' ORDER BY l.id",
                                             values))
        {
            if (row[4])
            {
                plan.left.push_back(shown_value(*row[0]) + "  " + *row[4]);
                continue;
            }

            plan.back.push_back({*row[0], *row[1], "", *row[2], *row[3]});

            if (!std::ranges::contains(plan.steps, *row[3]))
            {
                plan.steps.push_back(*row[3]);
            }
        }

        auto stay = ask(database, "SELECT count(*) FILTER (WHERE first = 'i'), count(*) FILTER (WHERE first = 'd') FROM (SELECT (array_agg(op ORDER BY id))[1] AS first, "
                                   "(array_agg(op ORDER BY id DESC))[1] AS last FROM (" + lines + ") w GROUP BY key) r WHERE last <> 'd'",
                                   values);

        plan.came = std::stoll(*stay.front()[0]);
        plan.again = std::stoll(*stay.front()[1]);

        // Columns of rows that were there all the time: from what they were at the first change to what they are now, when that is still what the last one left
        std::vector<std::string> fixed = ansekai::office::words_of(table.fixed);

        std::ranges::copy(ansekai::office::words_of(table.marked), std::back_inserter(fixed));
        values.emplace_back(array_of(fixed));

        for (const Row &row : ask(database, "WITH l AS (" + lines + "), c AS (SELECT l.key, e.name, (array_agg(l.was -> e.name ORDER BY l.id))[1] AS was, (array_agg(l.now -> e.name ORDER BY l.id DESC))[1] AS now, "
                                             "string_agg(DISTINCT l.step::text, ' ' ORDER BY l.step::text) AS steps "
                                             "FROM l CROSS JOIN LATERAL jsonb_object_keys(l.now) e(name) WHERE l.op = 'u' AND NOT EXISTS (SELECT FROM l o WHERE o.key = l.key AND o.op <> 'u') GROUP BY 1, 2), "
                                             "d AS (SELECT c.*, n.row, n.row ? c.name AS there, c.name = ANY($5::text[]) AS stays, (n.row -> c.name) IS DISTINCT FROM c.now AS since "
                                             "FROM c JOIN " + now + " n ON n.key = c.key WHERE c.was IS DISTINCT FROM c.now) "
                                             "SELECT key::text, jsonb_object_agg(name, was) FILTER (WHERE there AND NOT stays AND NOT since)::text, "
                                             "jsonb_object_agg(name, now) FILTER (WHERE there AND NOT stays AND NOT since)::text, "
                                             "string_agg(name, ', ' ORDER BY name) FILTER (WHERE there AND stays), string_agg(name, ', ' ORDER BY name) FILTER (WHERE there AND since AND NOT stays), "
                                             "bool_or(row ->> 'deleted_at' IS NOT NULL), string_agg(name || ' ' || steps, ', ' ORDER BY name) FILTER (WHERE there AND NOT stays AND NOT since) FROM d GROUP BY key ORDER BY key::text",
                                             values))
        {
            std::string key = shown_value(*row[0]);

            if (row[3])
            {
                plan.left.push_back(key + "  " + *row[3] + " never goes back this way");
            }

            if (row[4])
            {
                plan.left.push_back(key + "  " + *row[4] + " changed again since");
            }

            if (row[1] && table.name == "games" && row[5] == "t")
            {
                plan.left.push_back(key + "  its owner deleted it");
            }
            else if (row[1])
            {
                plan.changed.push_back({*row[0], *row[1], *row[2], "", *row[6]});
            }
        }

        return plan;
    }

    // What a row gets, a line for each column. Hashes come back without a word, there is nothing to read in one
    void print_columns(Database &database, const Table &table, const Change &change)
    {
        for (const Row &row : ask(database, "SELECT t.key, t.value::text, f.value::text FROM jsonb_each($1::jsonb) t LEFT JOIN jsonb_each(NULLIF($2, '')::jsonb) f ON f.key = t.key "
                                             "WHERE ($2 <> '' OR t.value <> 'null') AND t.key <> ALL($3::text[]) ORDER BY t.key",
                                             {change.to, change.from, array_of(ansekai::office::words_of(table.marked))}))
        {
            std::cout << "      " << shown_value(*row[0]) << ": " << (row[2] ? shown_value(*row[2]) + " becomes " : "") << shown_value(*row[1]) << "\n";
        }
    }

    // The columns a row gets, as one text
    std::string columns_of(const Change &change)
    {
        std::string columns;
        const nlohmann::json row = ansekai::core::parse_json(change.to);

        for (const auto &[name, value] : row.items())
        {
            columns += (columns.empty() ? "" : ", ") + name;
        }

        return columns;
    }

    void print(Database &database, const Table &table, const std::string &title, const std::vector<Change> &changes)
    {
        if (changes.empty())
        {
            return;
        }

        std::cout << title << ", " << changes.size() << (changes.size() == 1 ? " row" : " rows") << "\n";

        // A mistake changes many rows in one go, and those are counted. Who bought a plan in that time, lowered a limit or was banned did it in a transaction of its own:
        // that row is always here, it isn't taken back unseen
        std::map<std::string, std::vector<const Change *>> ways;

        for (const Change &change : changes)
        {
            auto &together = ways[change.way];

            together.push_back(&change);

            if (together.size() <= kShown)
            {
                std::cout << "   " << shown_value(change.key) << "\n";
                print_columns(database, table, change);
            }
        }

        for (const auto &[way, together] : ways)
        {
            if (together.size() > kShown)
            {
                const Change &one = *together.front();

                std::cout << "   and " << together.size() - kShown << " more that " << (one.from.empty() ? "went" : "changed") << " together with " << shown_value(one.key)
                          << (one.from.empty() ? "" : ": " + shown_value(columns_of(one))) << "\n";
            }
        }
    }

    // The words of a failed row for whoever looks at the screen
    std::string why_not(const DatabaseError &error)
    {
        if (error.state() == "23503")
        {
            return "what it hangs on isn't there, take that back first";
        }

        return error.unique_violation() ? "another row has its place now" : shown_value(error.what());
    }

    // Put a row back that is gone, "" or why it doesn't work
    std::string put_back(Database &database, const Table &table, const std::vector<Column> &columns, const Change &change)
    {
        // A hash of a hash is no password, only what was kept comes back. Nobody is an admin by coming back, and what was open before opens nothing any more
        std::string row = "$1::jsonb - $3::text[] || COALESCE(NULLIF($2, '')::jsonb, '{}')";

        if (table.name == "users")
        {
            row += " || jsonb_build_object('is_admin', false, 'access_epoch', ($1::jsonb ->> 'access_epoch')::int + 1, 'account_revision', ($1::jsonb ->> 'account_revision')::bigint + 1)";
        }

        std::vector<Value> values = {change.to, change.kept, array_of(ansekai::office::words_of(table.marked))};
        std::string names;

        // A column that is newer than the row isn't in it and gets its default
        for (const Row &name : ask(database, "SELECT jsonb_object_keys(" + row + ")", values))
        {
            if (std::ranges::contains(columns, *name[0], &Column::name))
            {
                names += (names.empty() ? "" : ", ") + ansekai::office::quoted(*name[0]);
            }
        }

        try
        {
            Transaction transaction(database);
            auto done = ask(database, std::format("INSERT INTO public.{} ({}) OVERRIDING SYSTEM VALUE SELECT {} FROM jsonb_populate_record(NULL::public.{}, {}) ON CONFLICT DO NOTHING RETURNING 1",
                                                   ansekai::office::quoted(table.name), names, names, ansekai::office::quoted(table.name), row),
                                       values);

            transaction.commit(kAnswer);

            return done.empty() ? "another row has its place now" : "";
        }
        catch (const DatabaseError &error)
        {
            if (error.unavailable())
            {
                throw;
            }

            return why_not(error);
        }
    }

    // Change a row back, only when it still is what was on the screen
    std::string change_back(Database &database, const Asked &asked, const std::vector<Column> &columns, const Change &change)
    {
        const Table &table = *asked.table;
        std::string place = ansekai::office::quoted(table.name);
        std::string set;
        std::string where;

        for (const Row &row : ask(database, "SELECT jsonb_object_keys($1::jsonb)", {change.to}))
        {
            std::string name = ansekai::office::quoted(*row[0]);

            set += std::format("{}{} = v.{}", set.empty() ? "" : ", ", name, name);
        }

        for (const std::string &name : ansekai::office::words_of(table.key))
        {
            where += std::format("r.{} = k.{} AND ", ansekai::office::quoted(name), ansekai::office::quoted(name));
        }

        // The servers of its games hear of an account that has a higher number than the one they know
        set += table.name == "users" ? ", account_revision = r.account_revision + 1" : "";

        try
        {
            Transaction transaction(database);

            // The database wrote down every plan of that time as one the account had. Use counts against the best plan of its month, so it would be free until then
            if (table.name == "users" && ansekai::core::parse_json(change.to).contains("plan"))
            {
                ask(database, "DELETE FROM plan_history WHERE user_id = ($1::jsonb ->> 'id')::uuid AND since BETWEEN $2::timestamptz AND COALESCE($3::timestamptz, 'infinity')",
                    {change.key, asked.from, asked.until.empty() ? Value() : Value(asked.until)});
            }

            auto done = ask(database, std::format("UPDATE public.{0} r SET {1} FROM jsonb_populate_record(NULL::public.{0}, $1::jsonb) k, jsonb_populate_record(NULL::public.{0}, $2::jsonb) v WHERE {2}"
                                                   "(SELECT bool_and((to_jsonb(x) -> e.key) IS NOT DISTINCT FROM e.value) FROM (SELECT {3}) x, jsonb_each($3::jsonb) e) RETURNING 1",
                                                   place, set, where, row_of(table, columns, "r")),
                                       {change.key, change.to, change.from});

            if (!done.empty())
            {
                transaction.commit(kAnswer);
            }

            return done.empty() ? "it changed since you looked" : "";
        }
        catch (const DatabaseError &error)
        {
            if (error.unavailable())
            {
                throw;
            }

            return why_not(error);
        }
    }

    void print_left(const std::vector<std::string> &left)
    {
        if (left.empty())
        {
            return;
        }

        std::cout << "Left alone\n";

        for (const std::string &line : left | std::views::take(kShown))
        {
            std::cout << "   " << line << "\n";
        }

        std::cout << (left.size() > kShown ? std::format("   and {} more\n", left.size() - kShown) : "");
    }

    // One line of whoever sits there, nothing when nobody does
    bool agreed(const std::string &word)
    {
        std::string answer;

        std::cout << "\nType " << word << " to do it, anything else leaves everything as it is: " << std::flush;

        return std::getline(std::cin, answer) && answer == word;
    }

    // Moments of the log that matter to somebody who looks for something in it
    void print_reach(Database &database, const Asked &asked)
    {
        auto oldest = ask(database, "SELECT " ANSEKAI_MOMENT("min(at)") ", min(at) > $1::timestamptz FROM (SELECT at FROM " ANSEKAI_LINES " l UNION ALL SELECT at FROM office.log_batches) o", {asked.from}).front();

        if (oldest[0] && oldest[1] == "t")
        {
            std::cout << "The log reaches back to " << *oldest[0] << " UTC, what happened before that isn't in it.\n";
        }

        for (const Row &row : ask(database, "SELECT " ANSEKAI_MOMENT("away_since") ", " ANSEKAI_MOMENT("at") ", lines > 0 FROM office.log_batches WHERE away_since IS NOT NULL AND at >= $1::timestamptz "
                                             "AND away_since <= COALESCE($2::timestamptz, 'infinity') ORDER BY batch",
                                             {asked.from, asked.until.empty() ? Value() : Value(asked.until)}))
        {
            std::cout << (*row[2] == "t" ? "The log lost lines between " + *row[0] + " and " + *row[1] + " UTC, not everything that happened then is in it.\n"
                                         : "The log wasn't on from " + *row[0] + " to " + *row[1] + " UTC, what happened then isn't in it.\n");
        }

        // It is off right now, and the place where it was away is only written down once it begins again
        for (const Row &row : ask(database, "SELECT " ANSEKAI_MOMENT("seen_at") ", why FROM office.log_word WHERE until <= clock_timestamp() AND seen_at <= COALESCE($1::timestamptz, 'infinity')",
                                             {asked.until.empty() ? Value() : Value(asked.until)}))
        {
            std::cout << "The log isn't on since " << *row[0] << " UTC, what happened after that isn't in it." << (row[1]->empty() ? "" : " " + shown_value(*row[1]) + ".") << "\n";
        }
    }

    int show_steps(Database &database, const Table &table)
    {
        auto steps = ask(database, std::format("SELECT " ANSEKAI_MOMENT("min(at)") ", count(*) FILTER (WHERE op = 'd'), count(*) FILTER (WHERE op = 'u'), count(*) FILTER (WHERE op = 'i') "
                                                "FROM " ANSEKAI_LINES " l WHERE name = $1 GROUP BY step ORDER BY min(at) DESC LIMIT {}",
                                                kStepsShown),
                                    {std::string(table.name)});

        for (const Row &row : steps)
        {
            std::cout << *row[0] << " UTC   " << *row[1] << " went, " << *row[2] << " changed, " << *row[3] << " came\n";
        }

        std::cout << (steps.empty() ? "Nothing happened to it in the time the log knows." : "Each line is one transaction, the newest first.") << std::endl;

        return 0;
    }

    // The batches the lines stand in: is every one still what it was when it got its number
    bool whole(Database &database, const Asked &asked)
    {
        return ask(database, "SELECT 1 FROM (SELECT b.batch, b.lines, b.chain, b.number, (SELECT p.chain FROM office.log_batches p WHERE p.batch = b.batch - 1) AS before, count(l.id) AS there, "
                              "string_agg(sha256(convert_to(concat_ws(E'\\n', l.id, to_jsonb(l.at AT TIME ZONE 'UTC'), l.step, l.name, l.op, l.key, COALESCE(l.was::text, '-'), COALESCE(l.now::text, '-'), COALESCE(l.kept::text, '-')), 'UTF8')), "
                              "''::bytea ORDER BY l.id) AS marks FROM office.log_batches b JOIN office.log_lines l ON l.batch = b.batch WHERE b.batch IN (SELECT batch FROM office.log_lines "
                              "WHERE name = $1 AND at >= $2::timestamptz AND at <= COALESCE($3::timestamptz, 'infinity')) GROUP BY b.batch) c WHERE there = lines AND before IS NOT NULL "
                              "AND chain <> encode(sha256(convert_to(before || ' ' || number || ' ' || batch || E'\\n', 'UTF8') || marks), 'hex') LIMIT 1",
                              {std::string(asked.table->name), asked.from, asked.until.empty() ? Value() : Value(asked.until)})
            .empty();
    }

    // What else went in the same transactions and hangs on it, like the games of an account
    void print_others(Database &database, const Asked &asked, const std::vector<std::string> &steps)
    {
        std::vector<std::string> others;
        auto went = ask(database, "SELECT name, count(*) FROM " ANSEKAI_LINES " l WHERE op = 'd' AND name <> $1 AND step::text = ANY($2::text[]) GROUP BY name", {std::string(asked.table->name), array_of(steps)});

        for (const Table &table : ansekai::office::tables() | std::views::drop(asked.table - ansekai::office::tables().data() + 1))
        {
            auto found = std::ranges::find_if(went, [&](const Row &row) { return *row[0] == table.name; });

            if (found != went.end() && table.back != Back::No)
            {
                others.push_back(std::format("   ansekai --undo {} \"{}\"{}   {} rows", table.name, asked.from, asked.until.empty() ? "" : " \"" + asked.until + "\"", *(*found)[1]));
            }
        }

        if (!others.empty())
        {
            std::cout << "\nThe same went in other tables. Look at them in this order, each one asks for itself:\n";
            std::ranges::copy(others, std::ostream_iterator<std::string>(std::cout, "\n"));
        }

        if (asked.table->name == "users" || asked.table->name == "games")
        {
            std::cout << "What was inside of a game on this server, its players, saves and files, isn't in this log. Only the backup of the night has it.\n";
        }
    }

    // A moment as it was typed, in the words of the database. Empty when it is none
    std::string moment_of(Database &database, const std::string &typed)
    {
        try
        {
            Transaction transaction(database);

            return *ask(database, "SELECT to_char($1::timestamptz AT TIME ZONE 'UTC', 'YYYY-MM-DD HH24:MI:SS.US') || '+00'", {typed}).front()[0];
        }
        catch (const DatabaseError &error)
        {
            if (error.unavailable())
            {
                throw;
            }

            return "";
        }
    }

    bool has_log(Database &database)
    {
        if (*ask(database, "SELECT to_regclass('office.log_lines') IS NOT NULL").front()[0] == "t" && *ask(database, "SELECT role FROM site_settings").front()[0] != "node")
        {
            return true;
        }

        std::cerr << "there is no log of changes here, only the main server has one" << std::endl;

        return false;
    }
} // namespace

/**
 * Take back what happened to a table
 */
int ansekai::office::log::undo(Database &database, const std::vector<std::string> &words)
{
    std::vector<std::string> places;
    Asked asked;

    for (std::size_t index = 0; index < words.size(); index++)
    {
        if (words[index] == "--key" && index + 1 < words.size())
        {
            asked.named.push_back(words[++index]);
        }
        else
        {
            places.push_back(words[index]);
        }
    }

    if (places.empty() || places.size() > 3 || places.front().starts_with("-"))
    {
        return help();
    }

    asked.table = table_named(places.front());

    if (asked.table == nullptr || asked.table->back == Back::No)
    {
        std::cerr << "the table " << shown_value(places.front()) << " can't be taken back" << std::endl;
        return 2;
    }

    // The log writes moments in UTC, and they are read back in it
    database.execute(std::format("SET timezone = 'UTC'; SET statement_timeout = {}", kStatement.count()));

    if (!has_log(database))
    {
        return 1;
    }

    if (places.size() == 1)
    {
        return show_steps(database, *asked.table);
    }

    asked.from = moment_of(database, places[1]);
    asked.until = places.size() == 3 ? moment_of(database, places[2]) : "";

    if (asked.from.empty() || (places.size() == 3 && asked.until.empty()))
    {
        std::cerr << "a moment is like \"2026-12-31 14:05:10\", in UTC" << std::endl;
        return 2;
    }

    print_reach(database, asked);

    if (!whole(database, asked))
    {
        std::cerr << "the log doesn't fit together there, somebody changed it. Nothing is taken back out of it, use a backup" << std::endl;
        return 1;
    }

    auto columns = columns_now(database, *asked.table);
    Plan plan = plan_of(database, asked, columns);
    bool money = asked.table->back == Back::Money;

    print(database, *asked.table, "Comes back", plan.back);
    print(database, *asked.table, money ? "Was changed. Payments never go back by themselves, this is only shown" : "Changes back", plan.changed);

    if (plan.came > 0)
    {
        std::cout << plan.came << (plan.came == 1 ? " row" : " rows") << " came in that time and stay\n";
    }

    if (plan.again > 0)
    {
        std::cout << plan.again << (plan.again == 1 ? " row went and is" : " rows went and are") << " there again\n";
    }

    print_left(plan.left);

    if (money)
    {
        plan.changed.clear();
    }
    else if (asked.table->back == Back::Changes && !plan.back.empty())
    {
        std::cout << "A row of this table that is gone comes only out of a backup\n";
        plan.back.clear();
    }

    if (plan.back.empty() && plan.changed.empty())
    {
        std::cout << "There is nothing to take back." << std::endl;
        return 0;
    }

    if (!agreed(money ? std::string(asked.table->name) : "yes"))
    {
        std::cout << "\nNothing was changed." << std::endl;
        return 1;
    }

    int64_t done = 0;
    std::vector<std::string> failed;

    // Each row by itself and saved at once: thousands of accounts held until the last one is back would keep the saves of their players waiting. One that is
    // cut in the middle is run again and goes on with what is left
    auto keep = [&](const Change &change, const std::string &why)
    {
        why.empty() ? static_cast<void>(done++) : failed.push_back(shown_value(change.key) + "  " + why);
    };

    for (const Change &change : plan.back)
    {
        keep(change, put_back(database, *asked.table, columns, change));
    }

    for (const Change &change : plan.changed)
    {
        keep(change, change_back(database, asked, columns, change));
    }

    std::cout << "\nDone, " << done << (done == 1 ? " row is" : " rows are") << " as before.\n";

    print_left(failed);

    if (!plan.steps.empty())
    {
        print_others(database, asked, plan.steps);
    }

    if (asked.table->name == "site_settings" || asked.table->name == "plans")
    {
        std::cout << "The server read this table when it started: systemctl restart ansekai-backend, its rooms end with it.\n";
    }

    std::cout << std::flush;

    return failed.empty() ? 0 : 1;
}

/**
 * Forget an account
 */
int ansekai::office::log::forget(Database &database, const std::vector<std::string> &words)
{
    if (words.size() != 1 || ansekai::db::id(words.front()) == ansekai::db::id(""))
    {
        std::cerr << "ansekai --forget <id of the account>" << std::endl;
        return 2;
    }

    std::string account = ansekai::db::id(words.front());

    database.execute(std::format("SET timezone = 'UTC'; SET statement_timeout = {}", kStatement.count()));

    if (!has_log(database))
    {
        return 1;
    }

    if (!ask(database, "SELECT 1 FROM users WHERE id = $1", {account}).empty())
    {
        std::cerr << "the account is still there, delete it first" << std::endl;
        return 1;
    }

    Transaction transaction(database);

    // Whoever gives lines their number waits a moment, no line gets away from here into the other table
    ask(database, "SELECT pg_advisory_xact_lock(7262342)");
    ask(database, "CREATE TEMP TABLE going ON COMMIT DROP AS WITH mine AS (SELECT DISTINCT name, key, was ->> 'email' AS email FROM " ANSEKAI_LINES " l "
                   "WHERE concat(key, was, now) LIKE '%' || $1 || '%') SELECT name, key FROM mine UNION SELECT l.name, l.key FROM " ANSEKAI_LINES " l "
                   "WHERE EXISTS (SELECT FROM jsonb_each_text(COALESCE(l.was, '{}') || COALESCE(l.now, '{}')) v WHERE v.value IN (SELECT email FROM mine WHERE name = 'users' AND email <> ''))",
                   {account});

    int64_t gone = 0;

    for (const char *place : {"office.log_lines", "office.log_fresh"})
    {
        gone += std::stoll(*ask(database, std::format("WITH d AS (DELETE FROM {} l USING going g WHERE g.name = l.name AND g.key = l.key RETURNING 1) SELECT count(*) FROM d", place)).front()[0]);
    }

    transaction.commit(kAnswer);
    std::cout << (gone == 0 ? "The log knows nothing of this account." : std::format("The log forgot {} lines, nothing of this account comes back out of it.", gone)) << std::endl;

    return 0;
}
