#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct pg_conn;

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

    private:
        std::string state_;
    };

    using Value = std::optional<std::string>;
    using Row = std::vector<Value>;
    using Rows = std::vector<Row>;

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
        Rows query(std::string_view sql, const std::vector<Value> &values = {});

        // Run many statements without values
        void execute(std::string_view sql);

        // Transactions that are open now, one inside another becomes a savepoint
        int transaction_depth = 0;

    private:
        pg_conn *connection_;
    };

    // Everything until commit() happens at once, leaving the scope without it undoes the work
    // One inside another only undoes its own part, the outer one decides about the rest
    class Transaction
    {
    public:
        // Begin
        explicit Transaction(Database &database);

        // Destructor
        ~Transaction();

        Transaction(const Transaction &) = delete;
        Transaction &operator=(const Transaction &) = delete;

        // Keep the work
        void commit();

    private:
        Database &database_;
        int depth_;
        bool finished_ = false;
    };

    // Set the address that thread_connection() uses
    void configure(std::string url);

    // Get the connection of this thread, it connects again if the old one is broken
    Database &thread_connection();
} // namespace ansekai::db
