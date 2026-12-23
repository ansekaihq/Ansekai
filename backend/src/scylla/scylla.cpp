#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/site.hpp"

#include <cassandra.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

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
constexpr std::chrono::seconds kRestAfterSilence(2); // How long nobody asks a cluster that just stayed silent

namespace
{
    using FuturePointer = std::unique_ptr<CassFuture, decltype(&cass_future_free)>;
    using StatementPointer = std::unique_ptr<CassStatement, decltype(&cass_statement_free)>;
    using ResultPointer = std::unique_ptr<const CassResult, decltype(&cass_result_free)>;
    using IteratorPointer = std::unique_ptr<CassIterator, decltype(&cass_iterator_free)>;

    // One login on the cluster. A new login is a new one of these, statements that run on the old one still end on it
    struct Connection
    {
        CassCluster *cluster = cass_cluster_new();
        CassSession *session = cass_session_new();

        Connection() = default;
        Connection(const Connection &) = delete;
        Connection &operator=(const Connection &) = delete;

        ~Connection()
        {
            cass_session_free(session);
            cass_cluster_free(cluster);
        }
    };

    using Login = std::pair<std::string, std::string>;

    std::mutex mutex;
    std::condition_variable login_wakes;
    std::shared_ptr<Connection> current; // The one that works, under the mutex like the two below
    std::string last_problem;
    std::string login_problem;           // Why the login of now isn't taken while the connection of the one before still works
    bool look_again = false;             // The login may have changed
    Login env_login;

    std::shared_ptr<Connection> connection()
    {
        std::scoped_lock lock(mutex);

        return current;
    }

    // The login the admin typed counts, then the one of the env file
    Login login()
    {
        auto settings = ansekai::site::settings();

        return settings && !settings->scylla_user.empty() ? Login{settings->scylla_user, settings->scylla_password} : env_login;
    }

    std::atomic<bool> configured = false;
    std::atomic<bool> ready = false;
    std::atomic<bool> answering = true; // The last statement got an answer, a timeout or no host says the cluster is away
    std::atomic<std::chrono::steady_clock::time_point> away_until{}; // Until then no statement is tried

    std::string error_of(CassFuture *future)
    {
        const char *message = nullptr;
        std::size_t size = 0;

        cass_future_error_message(future, &message, &size);

        return std::string(message, size);
    }

    // The cluster doesn't answer: a page that asks it five things waits for the first one only, and the threads of the server are free for the rest
    void went_away()
    {
        answering = false;
        away_until = std::chrono::steady_clock::now() + kRestAfterSilence;
    }

    // Wait for a future, an error is written once and counts as no answer. A try with a new login says nothing about the connection in use
    bool done(CassFuture *future, std::string_view what, bool in_use = true)
    {
        if (cass_future_wait_timed(future, kWaitMicros) == cass_false)
        {
            std::cerr << "scylla: " << what << " timed out" << std::endl;

            if (in_use)
            {
                went_away();
            }

            return false;
        }

        CassError code = cass_future_error_code(future);

        if (code != CASS_OK)
        {
            std::cerr << "scylla: " << what << " failed: " << error_of(future) << std::endl;

            // A wrong statement is no outage, only what says the cluster isn't there
            if (in_use && (code == CASS_ERROR_LIB_NO_HOSTS_AVAILABLE || code == CASS_ERROR_LIB_REQUEST_TIMED_OUT || code == CASS_ERROR_SERVER_UNAVAILABLE ||
                           code == CASS_ERROR_SERVER_READ_TIMEOUT || code == CASS_ERROR_SERVER_WRITE_TIMEOUT || code == CASS_ERROR_SERVER_OVERLOADED))
            {
                went_away();
            }

            return false;
        }

        if (in_use)
        {
            answering = true;
            away_until = std::chrono::steady_clock::time_point{};
        }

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

    // Remember why the cluster takes nothing, the network page shows it
    void keep_problem(CassFuture *future)
    {
        std::string text = cass_future_ready(future) == cass_true ? error_of(future) : "it didn't answer in time";
        std::scoped_lock lock(mutex);

        last_problem = text.substr(0, 200);
    }

    bool run(CassSession *session, const std::string &cql)
    {
        StatementPointer statement(cass_statement_new(cql.c_str(), 0), cass_statement_free);
        FuturePointer future(cass_session_execute(session, statement.get()), cass_future_free);

        if (!done(future.get(), cql.substr(0, 60), false))
        {
            keep_problem(future.get());
            return false;
        }

        return true;
    }

    // Every statement of every file ends with a semicolon and says IF NOT EXISTS, so every server can run them at every start
    bool apply_schema(CassSession *session, const std::string &folder)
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
                if (statement.find_first_not_of(" \t\r\n") != std::string::npos && !run(session, statement))
                {
                    return false;
                }
            }
        }

        return true;
    }

    // The certificate that signed the one of the cluster: with it every byte goes over TLS and only that cluster is trusted
    bool use_tls(CassCluster *cluster, const std::string &path)
    {
        std::ifstream input(path);
        std::stringstream pem;

        pem << input.rdbuf();

        std::unique_ptr<CassSsl, decltype(&cass_ssl_free)> ssl(cass_ssl_new(), cass_ssl_free);

        if (!input || cass_ssl_add_trusted_cert(ssl.get(), pem.str().c_str()) != CASS_OK)
        {
            std::scoped_lock lock(mutex);

            last_problem = "ANSEKAI_SCYLLA_CA is no certificate this server can read";
            std::cerr << "scylla: " << last_problem << ": " << path << std::endl;
            return false;
        }

        cass_ssl_set_verify_flags(ssl.get(), CASS_SSL_VERIFY_PEER_CERT);
        cass_cluster_set_ssl(cluster, ssl.get());

        return true;
    }

    // Open a connection with a login and put the schema in place, empty when the cluster takes neither
    std::shared_ptr<Connection> connect(const ansekai::core::Config &config, const std::string &folder, const Login &login)
    {
        auto made = std::make_shared<Connection>();
        CassCluster *cluster = made->cluster;

        cass_cluster_set_contact_points(cluster, config.scylla_hosts.c_str());
        cass_cluster_set_port(cluster, config.scylla_port);
        cass_cluster_set_connect_timeout(cluster, kConnectTimeoutMs);
        cass_cluster_set_request_timeout(cluster, kRequestTimeoutMs);

        if (!login.first.empty())
        {
            cass_cluster_set_credentials(cluster, login.first.c_str(), login.second.c_str());
        }

        if (!config.scylla_datacenter.empty())
        {
            cass_cluster_set_load_balance_dc_aware(cluster, config.scylla_datacenter.c_str(), 0, cass_false);
        }

        if (!config.scylla_ca.empty() && !use_tls(cluster, config.scylla_ca))
        {
            return nullptr;
        }

        FuturePointer opened(cass_session_connect(made->session, cluster), cass_future_free);

        if (!done(opened.get(), "connect", false))
        {
            keep_problem(opened.get());
            return nullptr;
        }

        // Every datacenter keeps the same number of copies, one of them is the datacenter near this server
        std::string keyspace = "CREATE KEYSPACE IF NOT EXISTS " + config.scylla_keyspace +
                               " WITH replication = {'class': 'NetworkTopologyStrategy', 'replication_factor': " + std::to_string(config.scylla_replication) + "}";

        CassSession *session = made->session;

        return run(session, keyspace) && run(session, "USE " + config.scylla_keyspace) && apply_schema(session, folder) ? made : nullptr;
    }

    // Keeps a connection with the login of now: until the first one works, and again after the admin typed another login
    void keep_connected(const ansekai::core::Config &config, const std::string &folder)
    {
        std::optional<Login> used;

        while (true)
        {
            Login wanted = login();

            if (!used || *used != wanted)
            {
                auto made = connect(config, folder, wanted);
                std::shared_ptr<Connection> before; // Closed after the lock, that waits for its last answers

                if (std::scoped_lock lock(mutex); made)
                {
                    before = std::exchange(current, std::move(made));
                    last_problem.clear();
                    login_problem.clear();
                    used = wanted;
                    answering = true;
                    ready = true;
                    std::cout << "scylla ready, keyspace " << config.scylla_keyspace << std::endl;
                }
                else if (ready)
                {
                    login_problem = "the login typed last isn't taken, the one before is still in use: " + last_problem;
                }
            }
            else
            {
                std::scoped_lock lock(mutex);

                login_problem.clear();
            }

            // With a connection the driver finds the cluster again by itself, only a new login needs this thread
            std::unique_lock lock(mutex);
            auto changed = [] { return look_again; };

            used && *used == wanted ? login_wakes.wait(lock, changed) : static_cast<void>(login_wakes.wait_for(lock, kRetryPeriod, changed));
            look_again = false;
        }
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

    {
        std::scoped_lock lock(mutex);

        env_login = {config.scylla_user, config.scylla_password};
    }

    std::thread([config, cql_folder] { keep_connected(config, cql_folder); }).detach();
}

/**
 * The login may be another one now
 */
void ansekai::scylla::login_changed()
{
    {
        std::scoped_lock lock(mutex);

        look_again = true;
    }

    login_wakes.notify_all();
}

/**
 * Why the cluster takes nothing
 */
std::string ansekai::scylla::problem()
{
    std::scoped_lock lock(mutex);

    // A connection that works with an old login ends with the next start, the admin has to know before that
    return !login_problem.empty() ? login_problem : ready && answering ? "" : last_problem;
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
    // The rest after a silence isn't for this one, it is what finds out that the cluster is back
    away_until = std::chrono::steady_clock::time_point{};

    return query("SELECT now() FROM system.local").has_value();
}

/**
 * Run a statement
 */
std::optional<Rows> ansekai::scylla::query(std::string_view cql, const std::vector<Value> &values)
{
    if (std::chrono::steady_clock::now() < away_until.load())
    {
        return std::nullopt;
    }

    auto used = connection();

    if (!used)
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

    FuturePointer future(cass_session_execute(used->session, statement.get()), cass_future_free);

    if (!done(future.get(), cql.substr(0, 60)))
    {
        keep_problem(future.get());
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
