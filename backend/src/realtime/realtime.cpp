#include "ansekai/realtime/realtime.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::db::Value;
using ansekai::realtime::Access;
using ansekai::realtime::Change;
using ansekai::realtime::Child;
using ansekai::realtime::Missed;
using ansekai::realtime::Node;
using ansekai::realtime::Reader;
using ansekai::realtime::Rules;
using ansekai::realtime::Write;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxPathSize = 256;
constexpr int kMaxDepth = 16;
constexpr int kMaxPaths = 10000;
constexpr int kKeptChanges = 1000;
constexpr int kMaxMissed = 200;
constexpr int kMaxChildren = 200;

#define ANSEKAI_NODE_COLUMNS "path, value::text, version, to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

namespace
{
    Node node_from(const Row &row)
    {
        return {*row[0], *row[1], std::stoll(*row[2]), *row[3]};
    }

    Access access_from(std::string_view name)
    {
        return name == "players" ? Access::Players : name == "shared" ? Access::Shared : name == "server" ? Access::Server : Access::Public;
    }

    // Every write of a game passes through its row, so revisions and the count stay right. The counters of the game come before it, like in every
    // other write of its data: a run that wrote data of a player has them already and wants the row of the game next, the other way round the two would
    // wait for each other
    void lock_game(Database &database, const std::string &game_id, int64_t &nodes)
    {
        auto lock = [&]
        {
            return database.query("WITH counters AS MATERIALIZED (SELECT 1 FROM game_storage WHERE game_id = $1 FOR UPDATE), "
                                  "first AS MATERIALIZED (SELECT count(*) AS locked FROM counters) "
                                  "SELECT g.nodes FROM first CROSS JOIN LATERAL (SELECT nodes FROM realtime_games WHERE game_id = $1 AND first.locked >= 0 FOR UPDATE) AS g",
                                  {game_id});
        };

        auto rows = lock();

        if (rows.empty())
        {
            database.query("INSERT INTO realtime_games (game_id) VALUES ($1) ON CONFLICT (game_id) DO NOTHING", {game_id});
            rows = lock();
        }

        nodes = std::stoll(*rows.front()[0]);
    }

    int64_t next_revision(Database &database, const std::string &game_id, int nodes_change, const std::string &path, const Value &value)
    {
        int64_t revision = std::stoll(*database.query("UPDATE realtime_games SET revision = revision + 1, nodes = nodes + $2 WHERE game_id = $1 RETURNING revision",
                                                      {game_id, std::to_string(nodes_change)})
                                           .front()[0]);

        database.query("INSERT INTO realtime_changes (game_id, revision, path, value) VALUES ($1, $2, $3, $4::jsonb)", {game_id, std::to_string(revision), path, value});
        database.query("DELETE FROM realtime_changes WHERE game_id = $1 AND revision <= $2", {game_id, std::to_string(revision - kKeptChanges)});

        return revision;
    }
} // namespace

/**
 * Get the access of a path
 */
Access Rules::access_of(std::string_view path) const
{
    while (!path.empty())
    {
        if (auto rule = paths.find(std::string(path)); rule != paths.end())
        {
            return rule->second;
        }

        std::size_t slash = path.rfind('/');

        path = slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
    }

    return default_access;
}

/**
 * Is the text a good path
 */
bool ansekai::realtime::valid_path(std::string_view path)
{
    if (path.empty() || path.size() > kMaxPathSize || path.front() == '/' || path.back() == '/' || path.contains("//"))
    {
        return false;
    }

    return std::ranges::count(path, '/') < kMaxDepth && std::ranges::all_of(path, [](unsigned char letter)
    {
        return std::isalnum(letter) != 0 || letter == '_' || letter == '-' || letter == '.' || letter == ':' || letter == '/';
    });
}

/**
 * Is the text a good access name
 */
bool ansekai::realtime::known_access(std::string_view name)
{
    return name == "public" || name == "players" || name == "shared" || name == "server";
}

/**
 * Read the rules from the settings of the module
 */
Rules ansekai::realtime::parse_rules(const std::string &settings)
{
    Rules rules;
    json value = ansekai::core::parse_json(settings);

    if (!value.is_object())
    {
        return rules;
    }

    rules.default_access = access_from(value.value("defaultAccess", "public"));

    auto paths = value.find("paths");

    if (paths != value.end() && paths->is_object())
    {
        for (const auto &[path, access] : paths->items())
        {
            if (access.is_string())
            {
                rules.paths.emplace(path, access_from(access.get<std::string>()));
            }
        }
    }

    return rules;
}

/**
 * Get who hears the changes of a path
 */
Reader ansekai::realtime::reader_of(Access access)
{
    return access == Access::Public ? Reader::Anyone : access == Access::Server ? Reader::Nobody : Reader::Players;
}

/**
 * Get the text that goes to listeners
 */
std::string ansekai::realtime::change_text(const Change &change)
{
    json text = {{"event", "realtime"}, {"path", change.path}, {"revision", change.revision}, {"deleted", !change.value}};

    text["value"] = change.value ? ansekai::core::stored_json(*change.value) : json(nullptr);

    return text.dump();
}

/**
 * Get one value
 */
std::optional<Node> ansekai::realtime::get_node(Database &database, const std::string &game_id, const std::string &path)
{
    auto rows = database.query("SELECT " ANSEKAI_NODE_COLUMNS " FROM realtime_nodes WHERE game_id = $1 AND path = $2", {game_id, path});

    if (rows.empty())
    {
        return std::nullopt;
    }

    return node_from(rows.front());
}

/**
 * Get the values at and under a path in order
 */
std::vector<Node> ansekai::realtime::list_nodes(Database &database, const std::string &game_id, const std::string &prefix, const std::string &after, int limit)
{
    // Slash comes right before the digit zero, so this range is exactly what starts with the path and a slash
    std::string low = prefix.empty() ? "" : prefix + "/";
    std::string high = prefix.empty() ? "~" : prefix + "0";

    auto rows = database.query("SELECT " ANSEKAI_NODE_COLUMNS " FROM realtime_nodes "
                               "WHERE game_id = $1 AND (path = $2 OR (path >= $3 AND path < $4)) AND path > $5 ORDER BY path LIMIT $6",
                               {game_id, prefix, low, high, after, std::to_string(limit)});

    std::vector<Node> nodes;

    for (const Row &row : rows)
    {
        nodes.push_back(node_from(row));
    }

    return nodes;
}

/**
 * Get the next level under a path for the panel
 */
std::vector<Child> ansekai::realtime::list_children(Database &database, const std::string &game_id, const std::string &prefix)
{
    std::string low = prefix.empty() ? "" : prefix + "/";
    std::string high = prefix.empty() ? "~" : prefix + "0";

    auto rows = database.query("SELECT name, paths FROM ("
                               "SELECT split_part(substr(path, $4::int), '/', 1) AS name, count(*) AS paths FROM realtime_nodes "
                               "WHERE game_id = $1 AND path >= $2 AND path < $3 GROUP BY 1) AS names ORDER BY name COLLATE \"C\" LIMIT $5",
                               {game_id, low, high, std::to_string(low.size() + 1), std::to_string(kMaxChildren)});

    std::vector<Child> children;

    for (const Row &row : rows)
    {
        children.push_back({*row[0], std::stoll(*row[1]), get_node(database, game_id, low + *row[0])});
    }

    return children;
}

/**
 * Write a value
 */
Write ansekai::realtime::set_node(Database &database, const std::string &game_id, const std::string &path, const std::string &value, std::optional<int64_t> version, Node &node)
{
    Transaction transaction(database);
    int64_t nodes = 0;

    lock_game(database, game_id, nodes);

    auto current = database.query("SELECT version, octet_length(path) + octet_length(value::text) FROM realtime_nodes WHERE game_id = $1 AND path = $2", {game_id, path});

    if (version && *version != (current.empty() ? 0 : std::stoll(*current.front()[0])))
    {
        return Write::VersionConflict;
    }

    if (current.empty() && nodes >= kMaxPaths)
    {
        return Write::TooManyPaths;
    }

    int64_t revision = next_revision(database, game_id, current.empty() ? 1 : 0, path, value);

    node = node_from(database.query("INSERT INTO realtime_nodes (game_id, path, value, version) VALUES ($1, $2, $3::jsonb, $4) "
                                    "ON CONFLICT (game_id, path) DO UPDATE SET value = EXCLUDED.value, version = EXCLUDED.version, updated_at = now() "
                                    "RETURNING " ANSEKAI_NODE_COLUMNS,
                                    {game_id, path, value, std::to_string(revision)})
                         .front());

    int64_t old_size = current.empty() ? 0 : std::stoll(*current.front()[1]);

    if (!ansekai::usage::fits_plan(database, game_id, old_size, static_cast<int64_t>(node.path.size() + node.value.size())))
    {
        return Write::StorageFull;
    }

    transaction.commit();

    return Write::Done;
}

/**
 * Delete a value
 */
std::optional<int64_t> ansekai::realtime::delete_node(Database &database, const std::string &game_id, const std::string &path, std::optional<int64_t> version)
{
    Transaction transaction(database);
    int64_t nodes = 0;

    lock_game(database, game_id, nodes);

    Value expected = version ? Value(std::to_string(*version)) : std::nullopt;

    if (database.query("DELETE FROM realtime_nodes WHERE game_id = $1 AND path = $2 AND ($3::bigint IS NULL OR version = $3::bigint) RETURNING path", {game_id, path, expected}).empty())
    {
        return std::nullopt;
    }

    int64_t revision = next_revision(database, game_id, -1, path, std::nullopt);

    transaction.commit();

    return revision;
}

/**
 * Get the revision of a game
 */
int64_t ansekai::realtime::current_revision(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT revision FROM realtime_games WHERE game_id = $1", {game_id});

    return rows.empty() ? 0 : std::stoll(*rows.front()[0]);
}

/**
 * Get the changes after a revision
 */
Missed ansekai::realtime::missed_changes(Database &database, const std::string &game_id, int64_t since)
{
    Missed missed;

    missed.revision = current_revision(database, game_id);

    if (since >= missed.revision)
    {
        // A client from the future means a game that started again
        missed.reset = since > missed.revision;
        return missed;
    }

    auto rows = database.query("SELECT revision, path, value::text FROM realtime_changes WHERE game_id = $1 AND revision > $2 ORDER BY revision LIMIT $3",
                               {game_id, std::to_string(since), std::to_string(kMaxMissed + 1)});

    // The first missed change is gone or the list is too long, reading again is cheaper
    if (rows.empty() || std::stoll(*rows.front()[0]) != since + 1 || rows.size() > kMaxMissed)
    {
        missed.reset = true;
        return missed;
    }

    for (const Row &row : rows)
    {
        missed.changes.push_back({std::stoll(*row[0]), *row[1], row[2]});
    }

    return missed;
}
