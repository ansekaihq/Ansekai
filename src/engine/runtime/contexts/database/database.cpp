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

        // First decide columns and column types
        std::unordered_map<const char *, DataType> columns_map;
        for (int i = 0; i < size; ++i)
        {
            size_t size;
            const char *column;
            cass_result_column_name(result, i, &column, &size);

            const CassDataType *data_type = cass_result_column_data_type(result, i);
            CassValueType value_type = cass_data_type_type(data_type);

            switch (value_type)
            {
            case CASS_VALUE_TYPE_UUID:
                columns_map[column] = DataType::TypeUuid;
                break;

            case CASS_VALUE_TYPE_TINY_INT: // 8 Bit - 1 Byte (Char)
                columns_map[column] = DataType::TypeChar;
                break;

            case CASS_VALUE_TYPE_VARCHAR:
            case CASS_VALUE_TYPE_TEXT:
                columns_map[column] = DataType::TypeText;
                break;

            case CASS_VALUE_TYPE_SMALL_INT: // 16 Bit - 2 Byte
                columns_map[column] = DataType::TypeInt16;
                break;

            case CASS_VALUE_TYPE_INT: // 32 Bit - 4 Byte
                columns_map[column] = DataType::TypeInt32;
                break;

            case CASS_VALUE_TYPE_BIGINT: // 64 Bit - 8 Byte
                columns_map[column] = DataType::TypeInt64;
                break;

            case CASS_VALUE_TYPE_BOOLEAN:
                columns_map[column] = DataType::TypeBool;
                break;

            default:
                columns_map[column] = DataType::TypeUndefined; // Read Response As Text
                break;
            }
        }

        // Take it column's values to res
        CassIterator *iterator = cass_iterator_from_result(result);
        size_t count = cass_result_row_count(result);
        res.rows = new Row[count];

        int iterator_count = 0;
        while (cass_iterator_next(iterator))
        {
            const CassRow *row = cass_iterator_get_row(iterator);

            res.size = count;
            res.rows[iterator_count].columns = new Column[columns_map.size()];

            int index = 0;
            for (auto column : columns_map)
            {
                res.rows[iterator_count].columns[index].key_ = column.first;
                res.rows[iterator_count].columns[index].type_ = column.second;

                const CassValue *val = cass_row_get_column_by_name(row, column.first);

                switch (column.second)
                {
                case DataType::TypeUuid:
                    cass_value_get_uuid(
                        val,
                        &res.rows[iterator_count].columns[index].value_.uuid_data_);
                    break;

                case DataType::TypeChar:
                    cass_value_get_int8(
                        val,
                        &res.rows[iterator_count].columns[index].value_.int8_data);
                    break;

                case DataType::TypeText:
                    size_t str_len;
                    cass_value_get_string(
                        val,
                        &res.rows[iterator_count].columns[index].value_.text_data, &str_len);
                    break;

                case DataType::TypeInt16:
                    cass_value_get_int16(
                        val,
                        &res.rows[iterator_count].columns[index].value_.int16_data_);
                    break;

                case DataType::TypeInt32:
                    cass_value_get_int32(
                        val,
                        &res.rows[iterator_count].columns[index].value_.int32_data_);
                    break;

                case DataType::TypeInt64:
                    cass_value_get_int64(
                        val,
                        &res.rows[iterator_count].columns[index].value_.int64_data_);
                    break;

                case DataType::TypeBool:
                    cass_value_get_bool(
                        val,
                        &res.rows[iterator_count].columns[index].value_.bool_data_);
                    break;

                case DataType::TypeUndefined:
                    size_t len;
                    cass_value_get_string(
                        val,
                        &res.rows[iterator_count].columns[index].value_.text_data, &len);
                    break;
                }

                ++index;
            }

            res.rows[iterator_count].column_size = index;
            ++iterator_count;
        }

        cass_statement_free(statement);
    }

    return res;
}

/**
 * Write to database
 */
bool Database::Write()
{
    const char *query = "INSERT INTO anteiku.test_table (id, created_at, name) VALUES (6f9ea351-e08d-4c26-af58-9af14fdbadb3, '2026-10-18T15:39:53.134Z', 'Demo Name');";

    CassFuture *future = cass_session_prepare(session_, query);

    if (!cass_future_wait_timed(future, 5000000))
    {
        cass_future_free(future);
        return false;
    }

    if (cass_future_error_code(future) != CASS_OK)
    {
        const char *message;
        size_t len;
        cass_future_error_message(future, &message, &len);
        // std::string(message, len);
        cass_future_free(future);
        return false;
    }

    const CassPrepared *prepared = cass_future_get_prepared(future);
    cass_future_free(future);
    CassStatement *statement = cass_prepared_bind(prepared);
    CassFuture *exec_future = cass_session_execute(session_, statement);

    if (!cass_future_wait_timed(exec_future, 5000000))
    {
        cass_statement_free(statement);
        cass_prepared_free(prepared);
        cass_future_free(exec_future);
        return false;
    }

    if (cass_future_error_code(exec_future) != CASS_OK)
    {
        const char *message;
        size_t len;
        cass_future_error_message(exec_future, &message, &len);

        cass_statement_free(statement);
        cass_prepared_free(prepared);
        cass_future_free(exec_future);
        return false;
    }

    cass_statement_free(statement);
    cass_prepared_free(prepared);
    cass_future_free(exec_future);

    return true;
}

/**
 * Check if still connection alive
 */
bool Database::IsConnected()
{
    if (session_ == nullptr)
        return false;

    CassMetrics metrics;
    cass_session_get_metrics(session_, &metrics);

    return metrics.stats.total_connections > 0;
}