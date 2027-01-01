#include "ansekai/office/keeper.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/office/papers.hpp"

#include <algorithm>
#include <format>
#include <map>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Rows;
using ansekai::db::Transaction;
using ansekai::db::Value;
using ansekai::office::Back;
using ansekai::office::Column;
using ansekai::office::Kept;
using ansekai::office::Table;

/**
 * Constants
 */
// A statement of the log may take longer than one of a request, nobody waits for it. PostgreSQL has to end it before the server gives up on the answer: a
// connection that is given up looks like a database that is away, to every thread
constexpr const char *kOurs = "SET LOCAL statement_timeout = '5min'; SET LOCAL lock_timeout = '1s'; SET LOCAL jit = off";
constexpr std::chrono::milliseconds kAnswer(5 * 60 * 1000 + 20 * 1000);
constexpr const char *kAlone = "SELECT pg_try_advisory_xact_lock(7262342)"; // Two servers on one database, like a release that takes over: one of them numbers
constexpr int kKeepDays = 7;
constexpr int kBusyRow = 1000; // Lines of one row, more than that are the first to go when room is short
constexpr int kBusyKeep = 100;
constexpr int64_t kFreshRoom = 8 * 1024 * 1024;

// The sum over the columns of a row, the same in whatever order they changed. A column without a value adds nothing, so a new empty one changes no sum
#define ANSEKAI_SUM(row) \
    "COALESCE((SELECT bit_xor(hashtextextended(e.key || '=' || e.value::text, 0)) FROM jsonb_each(" row ") e WHERE jsonb_typeof(e.value) <> 'null'), 0)"

#define ANSEKAI_KEY(key) "hashtextextended(" key "::text, 0)"

namespace
{
    // Every statement of the log goes through these two
    Rows ask(Database &database, const std::string &sql, const std::vector<Value> &values = {})
    {
        return database.query(sql, values, kAnswer);
    }

    void tell(Database &database, const std::string &sql)
    {
        database.execute(sql, kAnswer);
    }

    // Everything in here sees one moment, however long it takes, and nobody else numbers meanwhile. False when somebody does
    template <typename Work>
    bool at_one_moment(Database &database, Work &&work)
    {
        Transaction transaction(database);

        tell(database, "SET TRANSACTION ISOLATION LEVEL REPEATABLE READ");
        tell(database, kOurs);

        if (*ask(database, kAlone).front()[0] != "t")
        {
            return false;
        }

        work();
        transaction.commit(kAnswer);

        return true;
    }

    // A short step. Whoever wants the table it waits for waits behind it, so it gives up soon and comes back later
    struct Step
    {
        Transaction transaction;

        explicit Step(Database &database) : transaction(database) { tell(database, "SET LOCAL lock_timeout = '200ms'"); }
    };

    // Is everybody gone who wrote into the table before the log was on: such a change has no line, and as long as it isn't saved no shadow could show it.
    // For a moment nobody writes, then everybody goes on and the log hears of it
    bool all_on_the_log(Database &database, const Table &table)
    {
        try
        {
            Transaction transaction(database);

            tell(database, std::format("SET LOCAL lock_timeout = '20ms'; LOCK TABLE public.{} IN SHARE ROW EXCLUSIVE MODE", ansekai::office::quoted(table.name)));
            transaction.commit(kAnswer);

            return true;
        }
        catch (const DatabaseError &error)
        {
            if (!error.too_slow() && !error.deadlock())
            {
                throw;
            }

            return false;
        }
    }

    std::map<std::string, std::vector<Column>> columns_of_all(Database &database)
    {
        std::map<std::string, std::vector<Column>> columns;

        for (const auto &row : ask(database, "SELECT c.relname, a.attname, format_type(a.atttypid, NULL) FROM pg_attribute a JOIN pg_class c ON c.oid = a.attrelid "
                                              "WHERE c.relnamespace = 'public'::regnamespace AND c.relkind = 'r' AND a.attnum > 0 AND NOT a.attisdropped AND a.attgenerated = '' "
                                              "ORDER BY c.relname, a.attnum"))
        {
            columns[*row[0]].push_back({*row[1], *row[2]});
        }

        return columns;
    }

    struct Armed
    {
        std::string mark;
        int triggers = 0; // Those that are there and switched on
    };

    std::map<std::string, Armed> armed_tables(Database &database)
    {
        std::map<std::string, Armed> armed;

        for (const auto &row : ask(database, "SELECT a.name, a.mark, (SELECT count(*) FROM pg_trigger t WHERE t.tgrelid = to_regclass('public.' || quote_ident(a.name)) "
                                              "AND t.tgname LIKE 'office\\_log\\_%' AND t.tgenabled <> 'D') FROM office.log_armed a"))
        {
            armed[*row[0]] = {*row[1], std::stoi(*row[2])};
        }

        return armed;
    }

    std::string mark_of(const std::vector<std::string> &sql)
    {
        std::string all;

        for (const std::string &part : sql)
        {
            all += part + ";\n";
        }

        return ansekai::auth::sha256_hex(all);
    }

    // The triggers of a table for the columns it has. Its shadow was made for others, so it has to be made again
    void make_triggers(Database &database, const Table &table, const std::vector<std::string> &sql)
    {
        auto wanted = ansekai::office::trigger_names(table);

        for (const auto &row : ask(database, "SELECT tgname FROM pg_trigger WHERE tgrelid = to_regclass('public.' || quote_ident($1)) AND tgname LIKE 'office\\_log\\_%'", {std::string(table.name)}))
        {
            if (!std::ranges::contains(wanted, *row[0]))
            {
                tell(database, std::format("DROP TRIGGER {} ON public.{}", ansekai::office::quoted(*row[0]), ansekai::office::quoted(table.name)));
            }
        }

        for (const std::string &part : sql)
        {
            tell(database, part);
        }

        // One that was switched off stays so when it is made again
        for (const std::string &name : wanted)
        {
            tell(database, std::format("ALTER TABLE public.{} ENABLE TRIGGER {}", ansekai::office::quoted(table.name), name));
        }

        ask(database, "INSERT INTO office.log_armed (name, mark) VALUES ($1, $2) ON CONFLICT (name) DO UPDATE SET mark = EXCLUDED.mark, copied = ''", {std::string(table.name), mark_of(sql)});
    }

    // The same step for everybody who reads the tables: first what is there gets its number, then the shadows are those of this very moment
    int64_t number_here(Database &database, const std::string &number)
    {
        auto last = ask(database, "SELECT batch, chain FROM office.log_batches ORDER BY batch DESC LIMIT 1");
        std::string batch = std::to_string(last.empty() ? 1 : std::stoll(*last.front()[0]) + 1);

        auto taken = ask(database, "WITH taken AS (DELETE FROM office.log_fresh RETURNING id, at, step, name, op, key, was, now, kept), "
                                    "put AS (INSERT INTO office.log_lines (batch, id, at, step, name, op, key, was, now, kept, mark) SELECT $1::bigint, id, at, step, name, op, key, was, now, kept, "
                                    "sha256(convert_to(concat_ws(E'\\n', id, to_jsonb(at AT TIME ZONE 'UTC'), step, name, op, key, COALESCE(was::text, '-'), COALESCE(now::text, '-'), COALESCE(kept::text, '-')), 'UTF8')) FROM taken "
                                    "RETURNING id, mark, pg_column_size(key) + COALESCE(pg_column_size(was), 0) + COALESCE(pg_column_size(now), 0) + COALESCE(pg_column_size(kept), 0) + 200 AS bytes) "
                                    "SELECT count(*), sum(bytes), encode(sha256(convert_to($2 || ' ' || $3 || ' ' || $1 || E'\\n', 'UTF8') || string_agg(mark, ''::bytea ORDER BY id)), 'hex') FROM put",
                                    {batch, last.empty() ? "" : *last.front()[1], number});
        int64_t lines = std::stoll(*taken.front()[0]);

        if (lines == 0)
        {
            return 0;
        }

        ask(database, "INSERT INTO office.log_batches (batch, number, lines, bytes, chain) VALUES ($1, $2, $3, $4, $5)",
                       {batch, number, std::to_string(lines), taken.front()[1], taken.front()[2]});

        // The sums go in and out by themselves, so it doesn't matter in which order a row changed within the batch
        ask(database, "INSERT INTO office.log_shadow AS s (name, key, n, sum) SELECT name, key, sum(n), bit_xor(sum) FROM (SELECT l.name, " ANSEKAI_KEY("l.key") " AS key, "
                       "CASE l.op WHEN 'i' THEN 1 WHEN 'd' THEN -1 ELSE 0 END AS n, " ANSEKAI_SUM("l.was") " # " ANSEKAI_SUM("l.now") " AS sum FROM office.log_lines l "
                       "JOIN office.log_armed a ON a.name = l.name AND a.copied = a.mark WHERE l.batch = $1) c GROUP BY name, key "
                       "ON CONFLICT (name, key) DO UPDATE SET n = s.n + EXCLUDED.n, sum = s.sum # EXCLUDED.sum",
                       {batch});
        ask(database, "DELETE FROM office.log_shadow WHERE n = 0 AND sum = 0");

        // A row that went and wasn't what its lines said, or went without having come: a change is missing in the log. The table gets a new shadow
        for (const auto &row : ask(database, "SELECT name, count(*) FROM office.log_shadow WHERE n <= 0 GROUP BY name"))
        {
            ask(database, "UPDATE office.log_armed SET copied = '', missed = missed + $2::bigint WHERE name = $1", {*row[0], *row[1]});
            ask(database, "DELETE FROM office.log_shadow WHERE name = $1", {*row[0]});
        }

        return lines;
    }

    // Every row of a table as its shadow would have it
    std::string rows_of(const Table &table, const std::vector<Column> &columns)
    {
        return std::format("SELECT key, count(*) AS n, bit_xor(sum) AS sum FROM (SELECT " ANSEKAI_KEY("{}") " AS key, " ANSEKAI_SUM("to_jsonb(x)") " AS sum "
                           "FROM public.{} r CROSS JOIN LATERAL (SELECT {}) x) rows GROUP BY key",
                           ansekai::office::key_of(table, "x"), ansekai::office::quoted(table.name), ansekai::office::row_of(table, columns, "r"));
    }

    void copy_here(Database &database, const Table &table, const std::vector<Column> &columns)
    {
        ask(database, "DELETE FROM office.log_shadow WHERE name = $1", {std::string(table.name)});
        ask(database, std::format("INSERT INTO office.log_shadow (name, key, n, sum) SELECT '{}', key, n, sum FROM ({}) t", table.name, rows_of(table, columns)));
        ask(database, "UPDATE office.log_armed SET copied = mark, compared_at = now() WHERE name = $1", {std::string(table.name)});
    }
} // namespace

/**
 * Some more time for the triggers
 */
bool ansekai::office::keeper::lengthen(Database &database, std::chrono::seconds look)
{
    return !ask(database, "UPDATE office.log_word SET until = clock_timestamp() + $1::int * interval '1 second', seen_at = clock_timestamp() WHERE until > clock_timestamp() RETURNING 1",
                           {std::to_string(look.count() * kLooksOfWord)})
                .empty();
}

/**
 * Begin
 */
bool ansekai::office::keeper::begin(Database &database, std::chrono::seconds look)
{
    Step step(database);

    if (*ask(database, kAlone).front()[0] != "t")
    {
        return false;
    }

    auto before = ask(database, "SELECT seen_at, why FROM office.log_word");

    // Every shadow is made anew, so a line that was lost before this doesn't matter any more
    ask(database, "INSERT INTO office.log_word (until, lost) SELECT clock_timestamp() + $1::int * interval '1 second', last_value + is_called::int FROM office.log_lost "
                   "ON CONFLICT (one) DO UPDATE SET until = EXCLUDED.until, seen_at = clock_timestamp(), lost = EXCLUDED.lost, why = ''",
                   {std::to_string(look.count() * kLooksOfWord)});
    ask(database, "UPDATE office.log_armed SET copied = ''");

    // The place where the log was away stands in the log itself
    if (!before.empty())
    {
        ask(database, "INSERT INTO office.log_batches (batch, number, lines, bytes, chain, away_since) SELECT batch + 1, $1, 0, 0, encode(sha256(convert_to(chain || ' away', 'UTF8')), 'hex'), $2 "
                       "FROM office.log_batches ORDER BY batch DESC LIMIT 1",
                       {std::to_string(ansekai::office::number(database)), before.front()[0]});
    }

    step.transaction.commit(kAnswer);

    return !before.empty() && !before.front()[1]->empty();
}

/**
 * End
 */
bool ansekai::office::keeper::end(Database &database, std::string_view why)
{
    bool news = ask(database, "SELECT 1 FROM office.log_word WHERE why <> ''").empty();

    ask(database, "INSERT INTO office.log_word (until, why) VALUES ('-infinity', $1) ON CONFLICT (one) DO UPDATE SET until = '-infinity', why = EXCLUDED.why", {std::string(why)});

    return news;
}

/**
 * Give the disk its room back
 */
bool ansekai::office::keeper::clear(Database &database)
{
    try
    {
        Step step(database);

        // The last batch stays, the numbers go on after it
        tell(database, "TRUNCATE office.log_fresh, office.log_lines, office.log_shadow");
        ask(database, "DELETE FROM office.log_batches WHERE batch < (SELECT max(batch) FROM office.log_batches)");
        step.transaction.commit(kAnswer);

        return true;
    }
    catch (const DatabaseError &error)
    {
        if (!error.too_slow() && !error.deadlock())
        {
            throw;
        }

        return false;
    }
}

/**
 * Triggers for every table
 */
std::vector<std::string> ansekai::office::keeper::arm(Database &database)
{
    auto columns = columns_of_all(database);
    auto armed = armed_tables(database);
    std::vector<std::string> waiting;

    for (const Table &table : ansekai::office::tables())
    {
        if (table.kept == Kept::No || !columns.contains(std::string(table.name)))
        {
            continue;
        }

        auto sql = trigger_sql(table, kept_columns(table, columns.at(std::string(table.name))));
        auto now = armed.find(std::string(table.name));

        if (now != armed.end() && now->second.mark == mark_of(sql) && now->second.triggers == static_cast<int>(trigger_names(table).size()))
        {
            continue;
        }

        try
        {
            Step step(database);

            make_triggers(database, table, sql);
            step.transaction.commit(kAnswer);
        }
        catch (const DatabaseError &error)
        {
            if (error.unavailable())
            {
                throw;
            }

            waiting.push_back(std::format("{}: {}", table.name, error.what()));
        }
    }

    return waiting;
}

/**
 * Triggers for what a migration changed
 */
void ansekai::office::keeper::follow_migration(Database &database)
{
    if (*ask(database, "SELECT to_regclass('office.log_armed') IS NOT NULL").front()[0] != "t")
    {
        return;
    }

    auto armed = armed_tables(database);

    if (armed.empty())
    {
        return;
    }

    auto columns = columns_of_all(database);

    for (const Table &table : ansekai::office::tables())
    {
        auto before = armed.find(std::string(table.name));

        if (before == armed.end() || table.kept == Kept::No || !columns.contains(std::string(table.name)))
        {
            continue;
        }

        auto sql = trigger_sql(table, kept_columns(table, columns.at(std::string(table.name))));

        if (before->second.mark != mark_of(sql) || before->second.triggers != static_cast<int>(trigger_names(table).size()))
        {
            make_triggers(database, table, sql);
        }
    }
}

/**
 * Out of the way of a migration
 */
void ansekai::office::keeper::step_aside(Database &database)
{
    for (const Table &table : ansekai::office::tables())
    {
        if (table.kept == Kept::Rows && !table.apart.empty())
        {
            tell(database, std::format("DROP TRIGGER IF EXISTS office_log_update ON public.{}", ansekai::office::quoted(table.name)));
        }
    }
}

/**
 * No triggers any more
 */
bool ansekai::office::keeper::disarm(Database &database)
{
    bool all = true;

    for (const auto &row : ask(database, "SELECT t.tgrelid::regclass::text, t.tgname FROM pg_trigger t JOIN pg_class c ON c.oid = t.tgrelid "
                                          "WHERE c.relnamespace = 'public'::regnamespace AND t.tgname LIKE 'office\\_log\\_%'"))
    {
        try
        {
            Step step(database);

            tell(database, std::format("DROP TRIGGER IF EXISTS {} ON {}", ansekai::office::quoted(*row[1]), *row[0]));
            step.transaction.commit(kAnswer);
        }
        catch (const DatabaseError &error)
        {
            if (error.unavailable())
            {
                throw;
            }

            all = false;
        }
    }

    if (all)
    {
        ask(database, "DELETE FROM office.log_armed");
    }

    return all;
}

/**
 * Numbers for the lines that are there
 */
std::optional<int64_t> ansekai::office::keeper::number(Database &database)
{
    if (*ask(database, "SELECT EXISTS (SELECT FROM office.log_fresh)").front()[0] != "t")
    {
        return 0;
    }

    std::string number = std::to_string(ansekai::office::number(database));
    int64_t lines = 0;

    return at_one_moment(database, [&] { lines = number_here(database, number); }) ? std::optional(lines) : std::nullopt;
}

/**
 * The shadow of one table
 */
bool ansekai::office::keeper::copy_one(Database &database)
{
    const Table *next = nullptr;

    for (const auto &row : ask(database, "SELECT a.name FROM office.log_armed a, office.log_word w WHERE a.copied <> a.mark AND w.until > clock_timestamp() ORDER BY a.name"))
    {
        const Table *table = table_named(*row[0]);

        if (table != nullptr && table->kept == Kept::Rows && all_on_the_log(database, *table))
        {
            next = table;
            break;
        }
    }

    if (next == nullptr)
    {
        return false;
    }

    std::string number = std::to_string(ansekai::office::number(database));

    return at_one_moment(database, [&]
    {
        number_here(database, number);

        auto columns = kept_columns(*next, columns_of_all(database)[std::string(next->name)]);

        // Another release took the table over a moment ago, its triggers come first
        if (ask(database, "SELECT mark FROM office.log_armed WHERE name = $1", {std::string(next->name)}).front()[0] == mark_of(trigger_sql(*next, columns)))
        {
            copy_here(database, *next, columns);
        }
    });
}

/**
 * Compare a table with its shadow
 */
std::optional<int64_t> ansekai::office::keeper::compare(Database &database, const Table &table)
{
    std::string number = std::to_string(ansekai::office::number(database));
    std::optional<int64_t> differ;

    at_one_moment(database, [&]
    {
        number_here(database, number);

        auto columns = kept_columns(table, columns_of_all(database)[std::string(table.name)]);
        std::string mark = mark_of(trigger_sql(table, columns));

        if (ask(database, "SELECT 1 FROM office.log_armed WHERE name = $1 AND copied = mark AND mark = $2", {std::string(table.name), mark}).empty())
        {
            return;
        }

        differ = std::stoll(*ask(database, std::format("SELECT count(*) FROM ({}) t FULL JOIN (SELECT key, n, sum FROM office.log_shadow WHERE name = $1) s USING (key) "
                                                        "WHERE t.n IS DISTINCT FROM s.n OR t.sum IS DISTINCT FROM s.sum",
                                                        rows_of(table, columns)),
                                            {std::string(table.name)})
                                 .front()[0]);

        if (*differ > 0)
        {
            copy_here(database, table, columns);
            ask(database, "UPDATE office.log_armed SET missed = missed + $2::bigint WHERE name = $1", {std::string(table.name), std::to_string(*differ)});
        }
        else
        {
            ask(database, "UPDATE office.log_armed SET compared_at = now() WHERE name = $1", {std::string(table.name)});
        }
    });

    return differ;
}

/**
 * Rows that weren't what the lines said
 */
std::map<std::string, int64_t> ansekai::office::keeper::missed(Database &database)
{
    std::map<std::string, int64_t> missed;

    for (const auto &row : ask(database, "UPDATE office.log_armed a SET missed = 0 FROM (SELECT name, missed FROM office.log_armed) b WHERE b.name = a.name AND b.missed > 0 RETURNING b.name, b.missed"))
    {
        missed[*row[0]] = std::stoll(*row[1]);
    }

    return missed;
}

/**
 * Tables whose compare is due
 */
std::vector<const Table *> ansekai::office::keeper::not_compared(Database &database, const std::string &since)
{
    std::vector<const Table *> due;

    for (const auto &row : ask(database, "SELECT name FROM office.log_armed WHERE copied = mark AND compared_at < " + since + " ORDER BY name"))
    {
        if (const Table *table = table_named(*row[0]))
        {
            due.push_back(table);
        }
    }

    return due;
}

/**
 * Lines that couldn't be written
 */
int64_t ansekai::office::keeper::lost(Database &database)
{
    Step step(database);

    if (*ask(database, kAlone).front()[0] != "t")
    {
        return 0;
    }

    auto rows = ask(database, "WITH s AS MATERIALIZED (SELECT last_value + is_called::int AS at FROM office.log_lost), before AS MATERIALIZED (SELECT lost, seen_at FROM office.log_word) "
                               "UPDATE office.log_word w SET lost = s.at FROM s, before WHERE w.lost <> s.at RETURNING w.lost - before.lost, before.seen_at");

    if (rows.empty())
    {
        return 0;
    }

    // The place stands in the log itself: whoever looks for something of that time reads that not all of it is there
    ask(database, "INSERT INTO office.log_batches (batch, number, lines, bytes, chain, away_since) SELECT batch + 1, $1, $2, 0, encode(sha256(convert_to(chain || ' lost', 'UTF8')), 'hex'), $3 "
                   "FROM office.log_batches ORDER BY batch DESC LIMIT 1",
                   {std::to_string(ansekai::office::number(database)), rows.front()[0], rows.front()[1]});
    step.transaction.commit(kAnswer);

    return std::stoll(*rows.front()[0]);
}

/**
 * Room for the lines to come
 */
ansekai::office::keeper::Room ansekai::office::keeper::sweep(Database &database, int64_t most)
{
    // Lines that got their number leave room behind in the table they came from. PostgreSQL sweeps it by itself, but after many at once it would count twice
    // until then. Nobody who writes waits for it
    if (std::stoll(*ask(database, "SELECT pg_relation_size('office.log_fresh')").front()[0]) > kFreshRoom)
    {
        tell(database, "VACUUM office.log_fresh");
    }

    Room room;
    Transaction transaction(database);

    tell(database, kOurs);

    // By the clock of the batches, the oldest one with lines first. An hour of them at once is little, and nobody waits for it
    ask(database, std::format("WITH old AS (DELETE FROM office.log_batches WHERE at < now() - interval '{} days' AND batch < (SELECT max(batch) FROM office.log_batches) RETURNING batch) "
                               "DELETE FROM office.log_lines WHERE batch <= (SELECT max(batch) FROM old)",
                               kKeepDays));

    auto bytes_of_lines = [&] { return std::stoll(*ask(database, "SELECT COALESCE(sum(bytes), 0) FROM office.log_batches").front()[0]); };

    if (bytes_of_lines() > most / 2)
    {
        room.shortened = true;
        room.most = *ask(database, "SELECT COALESCE((SELECT name FROM office.log_lines GROUP BY name ORDER BY count(*) DESC LIMIT 1), '')").front()[0];

        // What is left of a batch counts for it from then on
        ask(database, std::format("WITH busy AS (SELECT name, key FROM office.log_lines GROUP BY name, key HAVING count(*) > {}), "
                                   "placed AS (SELECT l.batch, l.id, row_number() OVER (PARTITION BY l.name, l.key ORDER BY l.id DESC) AS place FROM office.log_lines l JOIN busy b ON b.name = l.name AND b.key = l.key), "
                                   "gone AS (DELETE FROM office.log_lines l USING placed p WHERE l.batch = p.batch AND l.id = p.id AND p.place > {} RETURNING l.batch, "
                                   "pg_column_size(l.key) + COALESCE(pg_column_size(l.was), 0) + COALESCE(pg_column_size(l.now), 0) + COALESCE(pg_column_size(l.kept), 0) + 200 AS bytes) "
                                   "UPDATE office.log_batches b SET bytes = GREATEST(0, b.bytes - g.bytes) FROM (SELECT batch, sum(bytes) AS bytes FROM gone GROUP BY batch) g WHERE b.batch = g.batch",
                                   kBusyRow, kBusyKeep));

        // Still too many: the oldest go, down to a little less than that so the next minute has room
        ask(database, "WITH counted AS (SELECT batch, sum(bytes) OVER (ORDER BY batch DESC) AS from_here FROM office.log_batches), "
                       "old AS (DELETE FROM office.log_batches WHERE batch IN (SELECT batch FROM counted WHERE from_here > $1::bigint) AND batch < (SELECT max(batch) FROM office.log_batches) RETURNING batch) "
                       "DELETE FROM office.log_lines WHERE batch <= (SELECT max(batch) FROM old)",
                       {std::to_string(most * 2 / 5)});
    }

    auto size = ask(database, "SELECT sum(pg_total_relation_size(c.oid)), (SELECT COALESCE(extract(epoch FROM now() - min(at))::bigint / 3600, 0) FROM office.log_batches) FROM pg_class c "
                               "WHERE c.relnamespace = 'office'::regnamespace AND c.relkind = 'r' AND c.relname LIKE 'log\\_%'");

    room.bytes = std::stoll(*size.front()[0]);
    room.hours = std::stoll(*size.front()[1]);
    transaction.commit(kAnswer);

    return room;
}
