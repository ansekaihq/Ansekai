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
void Database::Init()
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
        fmt::println("{} - Database Connected Successfully!",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::bold, kName));
        return;
    }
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
}