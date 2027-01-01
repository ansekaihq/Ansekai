#pragma once

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct pg_conn;
struct pg_result;

namespace ansekai::db
{
    // Failed query, state is the SQLSTATE of PostgreSQL
    class DatabaseError : public std::runtime_error
    {
    public:
        DatabaseError(const std::string &message, std::string state);

        const std::string &state() const;

        // Did a UNIQUE constraint refuse the row
        bool unique_violation() const;

        // Is PostgreSQL away or not answering, rather than the statement wrong
        bool unavailable() const;

        // Did the statement pass the limits of its transaction, or the time any statement has
        bool too_slow() const;

        // Did PostgreSQL end this one because two transactions waited for each other, it works when it runs again
        bool deadlock() const;

        // Did the statement itself take too long and not another transaction in its way: too_slow() is both. The same one may never be quicker
        bool out_of_time() const;

        // May the same work go through a little later: the database was away, slow, full or busy, or another transaction was in the way
        bool passes() const;

    private:
        std::string state_;
    };

    using Value = std::optional<std::string>;
    using Row = std::vector<Value>;

    // The rows of an answer. The first one of none is an error like any other of the database: a vector would read memory that isn't there, and
    // an account or a game may go away between two statements
    class Rows : public std::vector<Row>
    {
    public:
        using std::vector<Row>::vector;

        const Row &front() const
        {
            return empty() ? throw DatabaseError("a row is gone that was there a moment ago", "02000") : std::vector<Row>::front();
        }

        Row &front()
        {
            return empty() ? throw DatabaseError("a row is gone that was there a moment ago", "02000") : std::vector<Row>::front();
        }
    };

    class Database;

    Database &thread_connection();

    // A connection to PostgreSQL, it blocks so it never runs on a network thread
    class Database
    {
    public:
        // Connect, throws DatabaseError on failure
        explicit Database(const std::string &url);

        // Destructor
        ~Database();

        Database(const Database &) = delete;
        Database &operator=(const Database &) = delete;

        // Run a statement, $1 and the others come from the values so they can't change the SQL
        // It gives up after the timeout, zero is the one of configure(). PostgreSQL ends a statement a little before that and the connection goes on,
        // so only a database that doesn't answer at all counts as away
        Rows query(std::string_view sql, const std::vector<Value> &values = {}, std::chrono::milliseconds timeout = {});

        // Run many statements without values
        void execute(std::string_view sql, std::chrono::milliseconds timeout = {});

        // Is the connection still good, one that PostgreSQL closed while it sat idle is found here before a statement fails on it
        bool alive();

        // Connect again after the connection broke. The object stays the same one, whoever holds it goes on with the new connection
        void connect_again();

        // The statement that failed last since a transaction began, for whoever ran code that kept the error to itself
        const std::optional<DatabaseError> &failure() const;

        // Transactions that are open now, one inside another becomes a savepoint
        int transaction_depth = 0;

    private:
        friend class Transaction;
        friend Database &thread_connection();

        // Connect, throws DatabaseError on failure
        void connect();

        // Did a statement fail in the transaction that is open, PostgreSQL saves nothing of it anymore
        bool transaction_failed() const;

        // Wait for the results of what was sent
        std::vector<pg_result *> results(std::chrono::milliseconds timeout);

        // The work of query() and execute(), those keep the error it ends with
        Rows ask(std::string_view sql, const std::vector<Value> &values, std::chrono::milliseconds timeout);
        void tell(std::string_view sql, std::chrono::milliseconds timeout);

        std::string url_;
        std::optional<DatabaseError> failure_;
        pg_conn *connection_ = nullptr;
        bool broken_ = false;
    };

    // How long the statements of a transaction may take and wait for a row that someone else holds. PostgreSQL ends one that takes longer and the
    // transaction with it, the connection stays good. Zero is what the connection has
    struct Limits
    {
        std::chrono::milliseconds statement{0};
        std::chrono::milliseconds lock{0};
    };

    // Everything until commit() happens at once, leaving the scope without it undoes the work
    // One inside another only undoes its own part, the outer one decides about the rest
    class Transaction
    {
    public:
        // Begin, one inside another has the limits of the outer one
        explicit Transaction(Database &database, Limits limits = {});

        // Destructor
        ~Transaction();

        Transaction(const Transaction &) = delete;
        Transaction &operator=(const Transaction &) = delete;

        // Keep the work, throws DatabaseError when a statement of it failed before: PostgreSQL would answer that and keep nothing.
        // Work that took longer than a query usually may gives the time of its statements here as well
        void commit(std::chrono::milliseconds timeout = {});

    private:
        Database &database_;
        int depth_;
        bool finished_ = false;
    };

    // The text of an id for a comparison with a column of ids, in small letters like the database writes it: one that is no id becomes the empty id,
    // which no row has.
    // An id as it comes from outside would stop the statement, and a column cast to text can't use its index
    std::string id(std::string_view text);

    // Wait in line under a name until this transaction ends: what counts and then adds does it alone, two at once can't both take the last place.
    // It needs an open transaction, the slow work comes before it
    void line_up(Database &database, const std::string &name);

    // Run work that is a transaction of its own, and again when it met another one in the opposite order
    template <typename Work> auto again_on_deadlock(Work &&work)
    {
        for (int attempt = 1;; attempt++)
        {
            try
            {
                return work();
            }
            catch (const DatabaseError &error)
            {
                if (!error.deadlock() || attempt == 3)
                {
                    throw;
                }
            }
        }
    }

    // Set the address that thread_connection() uses and how long a query may take
    void configure(std::string url, std::chrono::milliseconds timeout);

    // Get the connection of this thread, it connects again if the old one is broken. Inside a transaction it throws instead: what was done before
    // the connection broke is gone, so nothing after it may be kept
    Database &thread_connection();

    // Wait until the database takes a connection, the error of the last try once the time is up
    void wait_for_database(std::chrono::seconds at_most);
} // namespace ansekai::db
