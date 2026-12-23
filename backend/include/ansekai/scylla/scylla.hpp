#pragma once

#include "ansekai/core/config.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ansekai::scylla
{
    // A uuid for a ? of a statement, plain text binds as text
    struct Uuid
    {
        std::string text;
    };

    using Value = std::variant<std::string, int64_t, bool, Uuid>;

    // Every column comes as text: numbers in decimal, uuids in their usual form, timestamps in milliseconds, booleans as true or false
    using Row = std::vector<std::optional<std::string>>;
    using Rows = std::vector<Row>;

    // Connect to the cluster of .env and make the keyspace and the tables of the CQL folder
    // It keeps trying in the background, a server whose ScyllaDB is down still starts
    void start(const core::Config &config, const std::string &cql_folder);

    // The login of the cluster may have changed, on the network page or on the main of this node: the connection is made again with it when it did
    void login_changed();

    // What the cluster said last while it takes nothing, empty while it works
    std::string problem();

    // Does .env name a cluster at all
    bool enabled();

    // Is the schema in place and did the last statement get an answer, the driver reconnects by itself after this
    bool connected();

    // Ask the cluster something small so connected() knows again, it blocks up to the timeout of a statement
    bool probe();

    // Run a statement with a quorum of the local datacenter, empty means that the cluster didn't answer in time
    // It blocks, so it never runs on a network thread
    std::optional<Rows> query(std::string_view cql, const std::vector<Value> &values = {});
} // namespace ansekai::scylla
