#include "ansekai/scylla/scylla.hpp"

#include <cassandra.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <thread>

/**
 * Usings
 */
using ansekai::scylla::Rows;
using ansekai::scylla::Value;

/**
 * Constants
 */
constexpr unsigned kConnectTimeoutMs = 3000;
constexpr unsigned kRequestTimeoutMs = 5000;
constexpr cass_duration_t kWaitMicros = 6'000'000; // A little longer than the request timeout of the driver
constexpr std::chrono::seconds kRetryPeriod(5);

namespace
{
    using FuturePointer = std::unique_ptr<CassFuture, decltype(&cass_future_free)>;
    using StatementPointer = std::unique_ptr<CassStatement, decltype(&cass_statement_free)>;
    using ResultPointer = std::unique_ptr<const CassResult, decltype(&cass_result_free)>;
    using IteratorPointer = std::unique_ptr<CassIterator, decltype(&cass_iterator_free)>;

    CassCluster *cluster = nullptr;
    CassSession *session = nullptr;
    std::atomic<bool> configured = false;
    std::atomic<bool> ready = false;
    std::atomic<bool> answering = true; // The last statement got an answer, a timeout or no host says the cluster is away

    std::string error_of(CassFuture *future)
    {
        const char *message = nullptr;
        std::size_t size = 0;

        cass_future_error_message(future, &message, &size);

        return std::string(message, size);
    }

    // Wait for a future, an error is written once and counts as no answer
    bool done(CassFuture *future, std::string_view what)
    {
        if (cass_future_wait_timed(future, kWaitMicros) == cass_false)
        {
            std::cerr << "scylla: " << what << " timed out" << std::endl;
            answering = false;
            return false;
        }

        CassError code = cass_future_error_code(future);

        if (code != CASS_OK)
        {
            std::cerr << "scylla: " << what << " failed: " << error_of(future) << std::endl;

            // A wrong statement is no outage, only what says the cluster isn't there
            if (code == CASS_ERROR_LIB_NO_HOSTS_AVAILABLE || code == CASS_ERROR_LIB_REQUEST_TIMED_OUT || code == CASS_ERROR_SERVER_UNAVAILABLE ||
                code == CASS_ERROR_SERVER_READ_TIMEOUT || code == CASS_ERROR_SERVER_WRITE_TIMEOUT || code == CASS_ERROR_SERVER_OVERLOADED)
            {
                answering = false;
            }

            return false;
        }

        answering = true;
        return true;
    }

    std::optional<std::string> text_of(const CassValue *value)
    {
        if (value == nullptr || cass_value_is_null(value) == cass_true)
        {
            return std::nullopt;
        }

        switch (cass_value_type(value))
        {
        case CASS_VALUE_TYPE_BIGINT:
        case CASS_VALUE_TYPE_COUNTER:
        case CASS_VALUE_TYPE_TIMESTAMP:
        {
            cass_int64_t number = 0;
            cass_value_get_int64(value, &number);
            return std::to_string(number);
        }
        case CASS_VALUE_TYPE_BOOLEAN:
        {
            cass_bool_t flag = cass_false;
            cass_value_get_bool(value, &flag);
            return std::string(flag == cass_true ? "true" : "false");
        }
        case CASS_VALUE_TYPE_INT:
        {
            cass_int32_t number = 0;
            cass_value_get_int32(value, &number);
            return std::to_string(number);
        }
        case CASS_VALUE_TYPE_UUID:
        case CASS_VALUE_TYPE_TIMEUUID:
        {
            CassUuid uuid;
            char text[CASS_UUID_STRING_LENGTH];
            cass_value_get_uuid(value, &uuid);
            cass_uuid_string(uuid, text);
            return std::string(text);
        }
        default:
        {
            const char *text = nullptr;
            std::size_t size = 0;

            if (cass_value_get_string(value, &text, &size) != CASS_OK)
            {
                return std::nullopt;
            }

            return std::string(text, size);
        }
        }
    }

    bool run(const std::string &cql)
    {
        StatementPointer statement(cass_statement_new(cql.c_str(), 0), cass_statement_free);
        FuturePointer future(cass_session_execute(session, statement.get()), cass_future_free);

        return done(future.get(), cql.substr(0, 60));
    }

    // Every statement of every file ends with a semicolon and says IF NOT EXISTS, so every server can run them at every start
    bool apply_schema(const std::string &folder)
    {
        std::vector<std::filesystem::path> files;
        std::error_code error;

        // With every descriptor in use the folder can't be opened, that is a start that failed and is tried again, never a crash
        for (auto entry = std::filesystem::directory_iterator(folder, error); !error && entry != std::filesystem::directory_iterator(); entry.increment(error))
        {
            if (entry->path().extension() == ".cql")
            {
                files.push_back(entry->path());
            }
        }

        if (error)
        {
            std::cerr << "scylla schema: can't read " << folder << ": " << error.message() << std::endl;
            return false;
        }

        std::ranges::sort(files);

        for (const auto &file : files)
        {
            std::ifstream input(file);
            std::stringstream text;
            std::string line;

            // A file that didn't open would leave its tables out without a word
            if (!input)
            {
                std::cerr << "scylla schema: can't open " << file << std::endl;
                return false;
            }

            while (std::getline(input, line))
            {
                if (!line.starts_with("--"))
                {
                    text << line << '\n';
                }
            }

            std::string statement;

            while (std::getline(text, statement, ';'))
            {
                if (statement.find_first_not_of(" \t\r\n") != std::string::npos && !run(statement))
                {
                    return false;
                }
            }
        }

        return true;
    }

    bool connect(const ansekai::core::Config &config, const std::string &folder)
    {
        FuturePointer opened(cass_session_connect(session, cluster), cass_future_free);

        if (!done(opened.get(), "connect"))
        {
            return false;
        }

        // Every datacenter keeps the same number of copies, one of them is the datacenter near this server
        std::string keyspace = "CREATE KEYSPACE IF NOT EXISTS " + config.scylla_keyspace +
                               " WITH replication = {'class': 'NetworkTopologyStrategy', 'replication_factor': " + std::to_string(config.scylla_replication) + "}";

        return run(keyspace) && run("USE " + config.scylla_keyspace) && apply_schema(folder);
    }
} // namespace

/**
 * Connect to the cluster
 */
void ansekai::scylla::start(const core::Config &config, const std::string &cql_folder)
{
    if (config.scylla_hosts.empty())
    {
        return;
    }

    configured = true;

    // Warnings of the server, like a small replication on a machine of a developer, would fill the log
    cass_log_set_level(CASS_LOG_ERROR);

    cluster = cass_cluster_new();
    session = cass_session_new();

    cass_cluster_set_contact_points(cluster, config.scylla_hosts.c_str());
    cass_cluster_set_port(cluster, config.scylla_port);
    cass_cluster_set_connect_timeout(cluster, kConnectTimeoutMs);
    cass_cluster_set_request_timeout(cluster, kRequestTimeoutMs);

    if (!config.scylla_datacenter.empty())
    {
        cass_cluster_set_load_balance_dc_aware(cluster, config.scylla_datacenter.c_str(), 0, cass_false);
    }

    std::thread([config, cql_folder]
    {
        while (!connect(config, cql_folder))
        {
            std::this_thread::sleep_for(kRetryPeriod);
        }

        ready = true;
        std::cout << "scylla ready, keyspace " << config.scylla_keyspace << std::endl;
    }).detach();
}

/**
 * Does .env name a cluster
 */
bool ansekai::scylla::enabled()
{
    return configured;
}

/**
 * Is the session open
 */
bool ansekai::scylla::connected()
{
    return ready && answering;
}

/**
 * Ask the cluster something small, connected() follows the answer
 */
bool ansekai::scylla::probe()
{
    return query("SELECT now() FROM system.local").has_value();
}

/**
 * Run a statement
 */
std::optional<Rows> ansekai::scylla::query(std::string_view cql, const std::vector<Value> &values)
{
    if (!ready)
    {
        return std::nullopt;
    }

    StatementPointer statement(cass_statement_new_n(cql.data(), cql.size(), values.size()), cass_statement_free);

    cass_statement_set_consistency(statement.get(), CASS_CONSISTENCY_LOCAL_QUORUM);

    for (std::size_t index = 0; index < values.size(); index++)
    {
        if (const auto *text = std::get_if<std::string>(&values[index]))
        {
            cass_statement_bind_string_n(statement.get(), index, text->data(), text->size());
        }
        else if (const auto *number = std::get_if<int64_t>(&values[index]))
        {
            cass_statement_bind_int64(statement.get(), index, *number);
        }
        else if (const auto *flag = std::get_if<bool>(&values[index]))
        {
            cass_statement_bind_bool(statement.get(), index, *flag ? cass_true : cass_false);
        }
        else
        {
            CassUuid uuid;

            if (cass_uuid_from_string(std::get<Uuid>(values[index]).text.c_str(), &uuid) != CASS_OK)
            {
                return std::nullopt;
            }

            cass_statement_bind_uuid(statement.get(), index, uuid);
        }
    }

    FuturePointer future(cass_session_execute(session, statement.get()), cass_future_free);

    if (!done(future.get(), cql.substr(0, 60)))
    {
        return std::nullopt;
    }

    ResultPointer result(cass_future_get_result(future.get()), cass_result_free);
    IteratorPointer rows(cass_iterator_from_result(result.get()), cass_iterator_free);
    std::size_t columns = cass_result_column_count(result.get());
    Rows found;

    while (cass_iterator_next(rows.get()) == cass_true)
    {
        const CassRow *row = cass_iterator_get_row(rows.get());
        Row values_of_row;

        for (std::size_t column = 0; column < columns; column++)
        {
            values_of_row.push_back(text_of(cass_row_get_column(row, column)));
        }

        found.push_back(std::move(values_of_row));
    }

    return found;
}
