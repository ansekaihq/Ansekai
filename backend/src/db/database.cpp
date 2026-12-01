#include "ansekai/db/database.hpp"
#include "ansekai/metrics/metrics.hpp"

#include <libpq-fe.h>

#include <chrono>
#include <exception>
#include <format>
#include <memory>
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

namespace
{
    std::string g_url;
    thread_local std::unique_ptr<Database> t_connection;
    thread_local PGconn *t_raw_connection = nullptr;

    // Frees a result at the end of a scope
    struct ResultOwner
    {
        PGresult *result;

        ~ResultOwner()
        {
            PQclear(result);
        }
    };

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

Database::Database(const std::string &url) : connection_(PQconnectdb(url.c_str()))
{
    if (PQstatus(connection_) != CONNECTION_OK)
    {
        std::string message = PQerrorMessage(connection_);
        PQfinish(connection_);

        throw DatabaseError(message, "");
    }

    t_raw_connection = connection_;
}

Database::~Database()
{
    PQfinish(connection_);
}

/**
 * Run a statement
 */
Rows Database::query(std::string_view sql, const std::vector<Value> &values)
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

    std::vector<const char *> parameters;

    for (const Value &value : values)
    {
        parameters.push_back(value ? value->c_str() : nullptr);
    }

    std::string text(sql);

    ResultOwner owner{PQexecParams(connection_, text.c_str(), static_cast<int>(parameters.size()), nullptr,
                                   parameters.data(), nullptr, nullptr, 0)};

    check(owner.result, connection_);

    Rows rows;
    int columns = PQnfields(owner.result);

    for (int row = 0; row < PQntuples(owner.result); row++)
    {
        auto &output = rows.emplace_back();

        for (int column = 0; column < columns; column++)
        {
            if (PQgetisnull(owner.result, row, column))
            {
                output.emplace_back(std::nullopt);
            }
            else
            {
                output.emplace_back(PQgetvalue(owner.result, row, column));
            }
        }
    }

    return rows;
}

/**
 * Run many statements without values
 */
void Database::execute(std::string_view sql)
{
    std::string text(sql);
    ResultOwner owner{PQexec(connection_, text.c_str())};

    check(owner.result, connection_);
}

/**
 * Set the address of the thread connections
 */
void ansekai::db::configure(std::string url)
{
    g_url = std::move(url);
}

/**
 * Begin
 */
Transaction::Transaction(Database &database) : database_(database), depth_(database.transaction_depth)
{
    database_.execute(depth_ == 0 ? "BEGIN" : std::format("SAVEPOINT ansekai_{}", depth_));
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

    // A lost connection undoes the work by itself
    try
    {
        database_.execute(depth_ == 0 ? "ROLLBACK" : std::format("ROLLBACK TO SAVEPOINT ansekai_{}", depth_));
    }
    catch (const DatabaseError &)
    {
    }
}

/**
 * Keep the work
 */
void Transaction::commit()
{
    database_.execute(depth_ == 0 ? "COMMIT" : std::format("RELEASE SAVEPOINT ansekai_{}", depth_));
    database_.transaction_depth--;
    finished_ = true;
}

/**
 * Get the connection of this thread
 */
Database &ansekai::db::thread_connection()
{
    // PostgreSQL can restart while the server runs
    if (t_connection && PQstatus(t_raw_connection) != CONNECTION_OK)
    {
        t_connection.reset();
    }

    if (!t_connection)
    {
        t_connection = std::make_unique<Database>(g_url);
    }

    return *t_connection;
}
