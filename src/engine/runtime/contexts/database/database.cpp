#include "engine/runtime/contexts/database/database.hpp"

/**
 * Usings
 */
using Database = engine::runtime::contexts::database::Database;
using Log = engine::runtime::log::Log;

/**
 * Constructor
 */
Database::Database()
{
}

/**
 * Init Function
 */
bool Database::Init()
{
    /**
     * Init Dotenv
     */
    env_ = new Dotenv();
    env_->config(".env");

    /**
     * Init Cassandra
     */
    cass_cluster_set_contact_points(cluster_, env_->map["scylla_host"].c_str());
    cass_cluster_set_credentials(cluster_,
                                 env_->map["scylla_username"].c_str(),
                                 env_->map["scylla_password"].c_str());

    future_ = cass_session_connect(session_, cluster_);
    cass_future_wait(future_);

    if (cass_future_error_code(future_) == CASS_OK)
    {
        fmt::println("{} - Database connected successfully!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::bold, kName));
        return true;
    }

    fmt::println("{} - Database connection is not successfully!",
                 fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, kName));

    return false;
}

/**
 * Read Function
 */
Database::Response Database::Read(const char *table, const char **columns, size_t columns_size, const char **conditions, size_t conditions_size)
{
    Database::Response res;
    res.size = 0;

    if (columns_size != conditions_size)
    {
        Log::Err("[DATABASE] - Column and Condition length mismatch.");
        return res;
    }

    std::string query = fmt::format("SELECT * FROM {}", table);

    CassStatement *statement = cass_statement_new(query.c_str(), 0);
    CassFuture *future = cass_session_execute(session_, statement);

    if (cass_future_error_code(future) == CASS_OK)
    {
        const CassResult *result = cass_future_get_result(future);

        size_t size = cass_result_column_count(result);
        for (int i = 0; i < size; ++i)
        {
            const char *column;
            size_t size;
            cass_result_column_name(result, i, &column, &size);
        }

        CassIterator *iterator = cass_iterator_from_result(result);
        while (cass_iterator_next(iterator))
        {
            const CassRow *row = cass_iterator_get_row(iterator);
        }

        cass_statement_free(statement);
    }

    return res;
}