#include "ansekai/db/database.hpp"
#include "ansekai/metrics/metrics.hpp"

#include <libpq-fe.h>
#include <poll.h>
#include <sys/socket.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <exception>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

/**
 * Usings
 */
using Database = ansekai::db::Database;
using DatabaseError = ansekai::db::DatabaseError;
using Transaction = ansekai::db::Transaction;
using Rows = ansekai::db::Rows;
using Value = ansekai::db::Value;

/**
 * Constants
 */
constexpr const char *kUniqueViolation = "23505";
constexpr const char *kStatementTimeout = "57014"; // query_canceled
constexpr const char *kLockTimeout = "55P03";      // lock_not_available
constexpr const char *kDeadlock = "40P01";         // deadlock_detected
constexpr const char *kSerialization = "40001";    // serialization_failure
constexpr const char *kFull = "53300";             // too_many_connections
constexpr const char *kFailedTransaction = "25P02"; // in_failed_sql_transaction
constexpr const char *kUnavailable = "08006"; // connection_failure, also when PostgreSQL stopped answering
constexpr std::chrono::milliseconds kLeastMargin(200); // PostgreSQL ends a statement this long before the server gives up on the connection, a tenth
constexpr std::chrono::milliseconds kMostMargin(3000);  // of the time in between
constexpr std::chrono::milliseconds kLookedFor(200); // A new connection was made this shortly ago, the database is there
constexpr std::chrono::seconds kAwayFor(1); // After a failure every thread is told at once for this long, then one tries again

namespace
{
    std::string g_url;
    std::chrono::milliseconds g_timeout(30000);
    std::atomic<int64_t> g_away_until{0}; // steady_clock nanoseconds
    thread_local std::unique_ptr<Database> t_connection;

    int64_t now_nanos()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // The longest a statement may run, PostgreSQL ends it before the connection counts as gone
    std::chrono::milliseconds most_of_statement()
    {
        return g_timeout - std::clamp(g_timeout / 10, kLeastMargin, kMostMargin);
    }

    // A database that went away or hangs makes the others fail fast for a moment instead of each waiting out its timeout
    void went_away()
    {
        g_away_until = now_nanos() + std::chrono::duration_cast<std::chrono::nanoseconds>(kAwayFor).count();
    }

    // PostgreSQL is there and has no place for one more connection: the others go on with theirs
    bool is_full(PGconn *connection)
    {
        std::string_view message = PQerrorMessage(connection);

        return std::ranges::any_of(std::array<std::string_view, 3>{"too many clients", "remaining connection slots", "too many connections for"},
                                   [message](std::string_view part) { return message.contains(part); });
    }

    // A connection broke under a statement. That may be this one alone, PostgreSQL ends connections one by one too: only when no new one can be made the
    // database is away, for every thread. The statement itself isn't sent again by anybody here, it may have run
    void connection_broke()
    {
        static std::mutex mutex;
        static int64_t made_at = 0;

        std::scoped_lock lock(mutex);
        int64_t now = now_nanos();

        // Many break at the same moment, one look is enough for all of them
        if (now < g_away_until.load() || (made_at != 0 && now - made_at < std::chrono::duration_cast<std::chrono::nanoseconds>(kLookedFor).count()))
        {
            return;
        }

        const char *keys[] = {"connect_timeout", "dbname", nullptr};
        const char *values[] = {"2", g_url.c_str(), nullptr};
        std::unique_ptr<PGconn, decltype(&PQfinish)> fresh(PQconnectdbParams(keys, values, 1), PQfinish);

        if (PQstatus(fresh.get()) == CONNECTION_OK || is_full(fresh.get()))
        {
            made_at = now_nanos();
        }
        else
        {
            went_away();
        }
    }

    void throw_if_away()
    {
        if (now_nanos() < g_away_until.load())
        {
            throw DatabaseError("the database is unavailable", kUnavailable);
        }
    }

    void check(PGresult *result, PGconn *connection)
    {
        ExecStatusType status = PQresultStatus(result);

        if (status == PGRES_TUPLES_OK || status == PGRES_COMMAND_OK)
        {
            return;
        }

        const char *state = PQresultErrorField(result, PG_DIAG_SQLSTATE);

        throw DatabaseError(PQerrorMessage(connection), state != nullptr ? state : "");
    }
} // namespace

DatabaseError::DatabaseError(const std::string &message, std::string state)
    : std::runtime_error(message), state_(std::move(state))
{
}

const std::string &DatabaseError::state() const
{
    return state_;
}

bool DatabaseError::unique_violation() const
{
    return state_ == kUniqueViolation;
}

bool DatabaseError::unavailable() const
{
    return state_.starts_with("08");
}

bool DatabaseError::too_slow() const
{
    return state_ == kStatementTimeout || state_ == kLockTimeout;
}

bool DatabaseError::deadlock() const
{
    return state_ == kDeadlock;
}

/**
 * A statement that took too long itself
 */
bool DatabaseError::out_of_time() const
{
    return state_ == kStatementTimeout;
}

/**
 * Failures that pass
 */
bool DatabaseError::passes() const
{
    // Classes of SQLSTATE: resources are short, PostgreSQL ends the connection to stop or start again, its files had an error
    return unavailable() || too_slow() || deadlock() || state_ == kSerialization || state_.starts_with("53") || state_.starts_with("57P") || state_.starts_with("58");
}

Database::Database(const std::string &url) : url_(url)
{
    connect();
}

/**
 * The statement that failed last
 */
const std::optional<DatabaseError> &Database::failure() const
{
    return failure_;
}


void Database::connect()
{
    // The timeout of connecting comes first so one in the address wins, a database that takes the connection and never answers ends it
    std::string seconds = std::to_string(std::max<int64_t>(2, std::chrono::duration_cast<std::chrono::seconds>(g_timeout).count()));
    const char *keys[] = {"connect_timeout", "dbname", nullptr};
    const char *values[] = {seconds.c_str(), url_.c_str(), nullptr};

    connection_ = PQconnectdbParams(keys, values, 1);

    if (PQstatus(connection_) != CONNECTION_OK || PQsetnonblocking(connection_, 1) != 0)
    {
        std::string message = PQerrorMessage(connection_);
        bool full = is_full(connection_);

        PQfinish(std::exchange(connection_, nullptr));
        broken_ = true;

        if (full)
        {
            throw DatabaseError(message, kFull);
        }

        went_away();
        throw DatabaseError(message, kUnavailable);
    }

    // A statement that is only slow ends there and not here: what doesn't answer here counts as away, for every thread
    try
    {
        execute(std::format("SET statement_timeout = {}", most_of_statement().count()));
    }
    catch (const DatabaseError &)
    {
        PQfinish(std::exchange(connection_, nullptr));
        broken_ = true;

        throw;
    }
}

Database::~Database()
{
    PQfinish(connection_);
}

void Database::connect_again()
{
    PQfinish(std::exchange(connection_, nullptr));
    broken_ = false;
    transaction_depth = 0;
    connect();
}

bool Database::transaction_failed() const
{
    return PQtransactionStatus(connection_) == PQTRANS_INERROR;
}

bool Database::alive()
{
    if (broken_ || PQstatus(connection_) != CONNECTION_OK)
    {
        return false;
    }

    // An idle connection has nothing to read unless PostgreSQL closed it or told something, reading it finds out which. One that stops says so first and closes
    // then: only reading on finds the end, a statement on it would count as a database that is away for every thread
    for (pollfd waiting{.fd = PQsocket(connection_), .events = POLLIN, .revents = 0}; poll(&waiting, 1, 0) > 0;)
    {
        if (PQconsumeInput(connection_) == 0 || PQstatus(connection_) != CONNECTION_OK)
        {
            broken_ = true;
            return false;
        }
    }

    return true;
}

/**
 * Wait for the results of what was sent, throws when the connection breaks or the time runs out
 */
std::vector<PGresult *> Database::results(std::chrono::milliseconds timeout)
{
    auto deadline = std::chrono::steady_clock::now() + (timeout.count() > 0 ? timeout : g_timeout);
    std::vector<PGresult *> results;

    // Freed when something throws, handed over when all came
    struct Owner
    {
        std::vector<PGresult *> &results;

        ~Owner()
        {
            for (PGresult *result : results)
            {
                PQclear(result);
            }
        }
    } owner{results};

    auto lost = [this](const char *why)
    {
        // One that is there and says nothing is a database that hangs, a new connection would hang as well
        bool hangs = PQstatus(connection_) == CONNECTION_OK;
        std::string message = hangs ? why : PQerrorMessage(connection_);

        broken_ = true;
        hangs ? went_away() : connection_broke();

        // This thread may not use the database again for a long time, PostgreSQL would keep the transaction open until then and the rows it holds with it
        if (int socket = PQsocket(connection_); socket >= 0)
        {
            ::shutdown(socket, SHUT_RDWR);
        }

        return DatabaseError(message, kUnavailable);
    };

    auto wait = [&](short events)
    {
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());

        if (left.count() <= 0)
        {
            throw lost("the database didn't answer in time");
        }

        pollfd waiting{.fd = PQsocket(connection_), .events = events, .revents = 0};
        int ready = poll(&waiting, 1, static_cast<int>(left.count()));

        if (ready == 0)
        {
            throw lost("the database didn't answer in time");
        }
    };

    // What doesn't fit the socket at once goes out while the answers come in
    int flushed;

    while ((flushed = PQflush(connection_)) == 1)
    {
        wait(POLLIN | POLLOUT);

        if (PQconsumeInput(connection_) == 0)
        {
            throw lost("the connection to the database broke");
        }
    }

    if (flushed == -1)
    {
        throw lost("the connection to the database broke");
    }

    while (true)
    {
        if (PQconsumeInput(connection_) == 0)
        {
            throw lost("the connection to the database broke");
        }

        while (!PQisBusy(connection_))
        {
            PGresult *result = PQgetResult(connection_);

            if (result == nullptr)
            {
                if (PQstatus(connection_) != CONNECTION_OK)
                {
                    throw lost("the connection to the database broke");
                }

                std::vector<PGresult *> done;
                done.swap(results);

                return done;
            }

            results.push_back(result);
        }

        wait(POLLIN);
    }
}

/**
 * Run a statement
 */
Rows Database::query(std::string_view sql, const std::vector<Value> &values, std::chrono::milliseconds timeout)
{
    try
    {
        return ask(sql, values, timeout);
    }
    catch (const DatabaseError &error)
    {
        failure_ = error;
        throw;
    }
}

Rows Database::ask(std::string_view sql, const std::vector<Value> &values, std::chrono::milliseconds timeout)
{
    // Counted for the graphs when it ends, a query that throws counts as failed
    struct Timed
    {
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        int exceptions = std::uncaught_exceptions();

        ~Timed()
        {
            ansekai::metrics::query(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started),
                                    std::uncaught_exceptions() > exceptions);
        }
    } timed;

    if (broken_)
    {
        throw DatabaseError("the connection to the database broke", kUnavailable);
    }

    throw_if_away();

    std::vector<const char *> parameters;

    for (const Value &value : values)
    {
        parameters.push_back(value ? value->c_str() : nullptr);
    }

    std::string text(sql);

    if (PQsendQueryParams(connection_, text.c_str(), static_cast<int>(parameters.size()), nullptr, parameters.data(), nullptr, nullptr, 0) == 0)
    {
        broken_ = true;
        connection_broke();

        throw DatabaseError(PQerrorMessage(connection_), kUnavailable);
    }

    std::vector<PGresult *> results = this->results(timeout);
    std::vector<std::unique_ptr<PGresult, decltype(&PQclear)>> owners;

    for (PGresult *result : results)
    {
        owners.emplace_back(result, PQclear);
    }

    Rows rows;

    for (PGresult *result : results)
    {
        check(result, connection_);
    }

    if (results.empty())
    {
        return rows;
    }

    PGresult *result = results.back();
    int columns = PQnfields(result);

    for (int row = 0; row < PQntuples(result); row++)
    {
        auto &output = rows.emplace_back();

        for (int column = 0; column < columns; column++)
        {
            if (PQgetisnull(result, row, column))
            {
                output.emplace_back(std::nullopt);
            }
            else
            {
                output.emplace_back(PQgetvalue(result, row, column));
            }
        }
    }

    return rows;
}

/**
 * Run many statements without values
 */
void Database::execute(std::string_view sql, std::chrono::milliseconds timeout)
{
    try
    {
        tell(sql, timeout);
    }
    catch (const DatabaseError &error)
    {
        failure_ = error;
        throw;
    }
}

void Database::tell(std::string_view sql, std::chrono::milliseconds timeout)
{
    if (broken_)
    {
        throw DatabaseError("the connection to the database broke", kUnavailable);
    }

    throw_if_away();

    std::string text(sql);

    if (PQsendQuery(connection_, text.c_str()) == 0)
    {
        broken_ = true;
        connection_broke();

        throw DatabaseError(PQerrorMessage(connection_), kUnavailable);
    }

    std::vector<PGresult *> results = this->results(timeout);
    std::vector<std::unique_ptr<PGresult, decltype(&PQclear)>> owners;

    for (PGresult *result : results)
    {
        owners.emplace_back(result, PQclear);
    }

    for (PGresult *result : results)
    {
        check(result, connection_);
    }
}

/**
 * The text of an id for a comparison
 */
std::string ansekai::db::id(std::string_view text)
{
    bool good = text.size() == 36;

    for (std::size_t index = 0; good && index < text.size(); index++)
    {
        bool dash = index == 8 || index == 13 || index == 18 || index == 23;

        good = dash ? text[index] == '-' : std::isxdigit(static_cast<unsigned char>(text[index])) != 0;
    }

    if (!good)
    {
        return "00000000-0000-0000-0000-000000000000";
    }

    std::string id(text);

    std::ranges::transform(id, id.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

    return id;
}

/**
 * Wait in line under a name
 */
void ansekai::db::line_up(Database &database, const std::string &name)
{
    database.query("SELECT pg_advisory_xact_lock(hashtextextended($1, 0))", {name});
}

/**
 * Set the address of the thread connections
 */
void ansekai::db::configure(std::string url, std::chrono::milliseconds timeout)
{
    g_url = std::move(url);
    g_timeout = timeout;
}

/**
 * Begin
 */
Transaction::Transaction(Database &database, Limits limits) : database_(database), depth_(database.transaction_depth)
{
    if (depth_ == 0)
    {
        database_.failure_.reset();
    }

    if (depth_ == 0 && limits.statement.count() + limits.lock.count() > 0)
    {
        // Set for this transaction alone, they go with it. One that isn't given stays what the connection has, zero would be no limit at all
        std::string begin = "BEGIN";

        // Never longer than the connection itself waits for an answer: a row somebody holds would look like a database that is away, to every thread.
        // The wait for a row ends a little before the statement does, so the state of the error says which of the two it was
        auto statement = limits.statement.count() > 0 ? std::min(limits.statement, most_of_statement()) : most_of_statement();
        auto lock = std::min(limits.lock, statement - statement / 20);

        begin += limits.statement.count() > 0 ? std::format("; SET LOCAL statement_timeout = {}", statement.count()) : "";
        begin += limits.lock.count() > 0 ? std::format("; SET LOCAL lock_timeout = {}", lock.count()) : "";
        database_.execute(begin);
    }
    else
    {
        database_.execute(depth_ == 0 ? "BEGIN" : std::format("SAVEPOINT ansekai_{}", depth_));
    }

    database_.transaction_depth++;
}

/**
 * Destructor
 */
Transaction::~Transaction()
{
    if (finished_)
    {
        return;
    }

    database_.transaction_depth--;

    // A lost connection undoes the work by itself. One that is still there but wasn't told, because the database was away for a moment, is given up:
    // its transaction is open, and the next one on it would keep this work with its own
    try
    {
        database_.execute(depth_ == 0 ? "ROLLBACK" : std::format("ROLLBACK TO SAVEPOINT ansekai_{}", depth_));
    }
    catch (const DatabaseError &)
    {
        database_.broken_ = true;
    }
}

/**
 * Keep the work
 */
void Transaction::commit(std::chrono::milliseconds timeout)
{
    if (database_.transaction_failed())
    {
        throw DatabaseError("a statement of the transaction failed before", kFailedTransaction);
    }

    database_.execute(depth_ == 0 ? "COMMIT" : std::format("RELEASE SAVEPOINT ansekai_{}", depth_), timeout);
    database_.transaction_depth--;
    finished_ = true;
}

/**
 * Wait for the database at the start of the server
 */
void ansekai::db::wait_for_database(std::chrono::seconds at_most)
{
    auto deadline = std::chrono::steady_clock::now() + at_most;
    auto told = std::chrono::steady_clock::time_point{};

    while (true)
    {
        try
        {
            thread_connection();
            return;
        }
        catch (const DatabaseError &error)
        {
            auto now = std::chrono::steady_clock::now();

            if (now >= deadline)
            {
                throw;
            }

            // Once every ten seconds is enough to say why the start waits
            if (now - told >= std::chrono::seconds(10))
            {
                told = now;
                std::cerr << "waiting for the database: " << error.what() << std::endl;
            }

            // A failed connection makes every thread fail at once for a second, the next try comes after it
            std::this_thread::sleep_for(kAwayFor);
        }
    }
}

/**
 * Get the connection of this thread
 */
Database &ansekai::db::thread_connection()
{
    if (!t_connection)
    {
        throw_if_away();
        t_connection = std::make_unique<Database>(g_url);
    }

    // PostgreSQL can restart while the server runs
    if (!t_connection->alive())
    {
        if (t_connection->transaction_depth > 0)
        {
            t_connection->failure_ = DatabaseError("the connection to the database broke in the middle of a transaction", kUnavailable);
            throw *t_connection->failure_;
        }

        throw_if_away();
        t_connection->connect_again();
    }

    return *t_connection;
}
