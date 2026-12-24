#include "ansekai/data/data.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/data/leases.hpp"
#include "ansekai/rooms/watch.hpp"
#include "ansekai/usage/usage.hpp"

#include <cctype>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <format>

/**
 * Usings
 */
using ansekai::data::Access;
using ansekai::data::Entry;
using ansekai::data::Rules;
using ansekai::data::Write;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::db::Value;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxKeySize = 128;
constexpr int kMaxValueDepth = 32;

// A sum past the biggest double is refused: PostgreSQL would keep it, but nothing that reads JSON takes it back
#define ANSEKAI_MAX_NUMBER "1.7976931348623157e308::numeric"

#define ANSEKAI_ENTRY_COLUMNS "key, value::text, version, to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

namespace
{
    Entry entry_from(const Row &row)
    {
        return {*row[0], *row[1], std::stoll(*row[2]), *row[3]};
    }

    Access access_from(std::string_view name)
    {
        return name == "public" ? Access::Public : name == "server" ? Access::Server : Access::Private;
    }

    // Lock the player and count, two requests can't both take the last place. Done means there is room
    Write take_place(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key)
    {
        if (!ansekai::data::line_up(database, game_id, player_id))
        {
            return Write::NoPlayer;
        }

        auto rows = database.query("SELECT count(*), count(*) FILTER (WHERE key = $3) FROM player_data WHERE game_id = $1 AND player_id = $2",
                                   {game_id, player_id, key});

        return *rows.front()[1] != "0" || std::stoi(*rows.front()[0]) < ansekai::data::kMaxKeysPerPlayer ? Write::Done : Write::TooManyKeys;
    }

    // The size of a value in the same way as the trigger counts it
    int64_t saved_size(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key)
    {
        auto rows = database.query("SELECT octet_length(key) + octet_length(value::text) FROM player_data WHERE game_id = $1 AND player_id = $2 AND key = $3",
                                   {game_id, player_id, key});

        return rows.empty() ? 0 : std::stoll(*rows.front()[0]);
    }

    int64_t size_of(const Entry &entry)
    {
        return static_cast<int64_t>(entry.key.size() + entry.value.size());
    }

    // The answer of the member that holds the data, as a write here would give it
    Write forwarded_write(const json &forwarded, const std::string &key, Entry &entry)
    {
        const json &answer = forwarded["answer"];
        std::string error = answer.is_object() ? answer.value("error", "") : "";

        if (!error.empty())
        {
            return error == "version_conflict"   ? Write::VersionConflict
                   : error == "not_a_number"     ? Write::NotANumber
                   : error == "storage_full"     ? Write::StorageFull
                   : error == "player_not_found" ? Write::NoPlayer
                                                 : Write::TooManyKeys;
        }

        auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());

        entry = {key, forwarded.value("value", json(nullptr)).dump(), forwarded.value("version", int64_t(1)), std::format("{:%FT%TZ}", now)};

        return Write::Done;
    }
} // namespace

/**
 * Get the access of a key
 */
Access Rules::access_of(const std::string &key) const
{
    auto rule = keys.find(key);

    return rule == keys.end() ? default_access : rule->second;
}

/**
 * Stand in line for the data of a player
 */
bool ansekai::data::line_up(Database &database, const std::string &game_id, const std::string &player_id)
{
    // One trip to the database for both, one after the other
    auto rows = database.query("WITH counters AS MATERIALIZED (SELECT 1 FROM game_storage WHERE game_id = $1 FOR UPDATE), "
                               "first AS MATERIALIZED (SELECT count(*) AS locked FROM counters) "
                               "SELECT p.id FROM first CROSS JOIN LATERAL (SELECT id FROM players WHERE id = $2 AND game_id = $1 AND first.locked >= 0 FOR UPDATE) AS p",
                               {ansekai::db::id(game_id), ansekai::db::id(player_id)});

    return !rows.empty();
}

/**
 * Is the text a good key
 */
bool ansekai::data::valid_key(std::string_view key)
{
    return !key.empty() && key.size() <= kMaxKeySize && std::ranges::all_of(key, [](unsigned char letter)
    {
        return std::isalnum(letter) != 0 || letter == '_' || letter == '-' || letter == '.' || letter == ':';
    });
}

/**
 * Can PostgreSQL keep this JSON
 */
bool ansekai::data::storable(const json &value, int depth)
{
    if (depth > kMaxValueDepth)
    {
        return false;
    }

    if (value.is_string())
    {
        return !value.get_ref<const std::string &>().contains('\0');
    }

    if (value.is_object())
    {
        for (const auto &[key, item] : value.items())
        {
            if (key.contains('\0') || !storable(item, depth + 1))
            {
                return false;
            }
        }
    }
    else if (value.is_array())
    {
        for (const json &item : value)
        {
            if (!storable(item, depth + 1))
            {
                return false;
            }
        }
    }

    return true;
}

/**
 * Is the text a good access name
 */
bool ansekai::data::known_access(std::string_view name)
{
    return name == "private" || name == "public" || name == "server";
}

/**
 * Read the rules from the settings of the module
 */
Rules ansekai::data::parse_rules(const std::string &settings)
{
    Rules rules;
    json value = ansekai::core::parse_json(settings);

    if (!value.is_object())
    {
        return rules;
    }

    rules.default_access = access_from(value.value("defaultAccess", "private"));

    auto keys = value.find("keys");

    if (keys != value.end() && keys->is_object())
    {
        for (const auto &[key, access] : keys->items())
        {
            if (access.is_string())
            {
                rules.keys.emplace(key, access_from(access.get<std::string>()));
            }
        }
    }

    return rules;
}

/**
 * Get one value
 */
std::optional<Entry> ansekai::data::get_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key)
{
    ansekai::data::leases::before_access(database, game_id, player_id, false);

    auto rows = database.query("SELECT " ANSEKAI_ENTRY_COLUMNS " FROM player_data WHERE game_id = $1 AND player_id = $2 AND key = $3",
                               {game_id, player_id, key});

    if (rows.empty())
    {
        return std::nullopt;
    }

    return entry_from(rows.front());
}

/**
 * Get all values of a player
 */
std::vector<Entry> ansekai::data::list_entries(Database &database, const std::string &game_id, const std::string &player_id)
{
    ansekai::data::leases::before_access(database, game_id, player_id, false);

    auto rows = database.query("SELECT " ANSEKAI_ENTRY_COLUMNS " FROM player_data WHERE game_id = $1 AND player_id = $2 ORDER BY key",
                               {game_id, player_id});

    std::vector<Entry> entries;

    for (const Row &row : rows)
    {
        entries.push_back(entry_from(row));
    }

    return entries;
}

/**
 * Write a value
 */
Write ansekai::data::set_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                               const std::string &value, std::optional<int64_t> version, Entry &entry)
{
    json arguments = {player_id, key, json::parse(value)};

    if (version)
    {
        arguments.push_back(*version);
    }

    if (auto forwarded = ansekai::data::leases::forward(database, game_id, player_id, "set", arguments))
    {
        return forwarded_write(*forwarded, key, entry);
    }

    ansekai::data::leases::before_access(database, game_id, player_id, true);

    Transaction transaction(database);

    if (Write place = take_place(database, game_id, player_id, key); place != Write::Done)
    {
        return place;
    }

    int64_t old_size = saved_size(database, game_id, player_id, key);
    ansekai::db::Rows rows;

    if (!version)
    {
        rows = database.query("INSERT INTO player_data (game_id, player_id, key, value) VALUES ($1, $2, $3, $4::jsonb) "
                              "ON CONFLICT (game_id, player_id, key) DO UPDATE SET value = EXCLUDED.value, "
                              "version = player_data.version + 1, updated_at = now() RETURNING " ANSEKAI_ENTRY_COLUMNS,
                              {game_id, player_id, key, value});
    }
    else if (*version == 0)
    {
        rows = database.query("INSERT INTO player_data (game_id, player_id, key, value) VALUES ($1, $2, $3, $4::jsonb) "
                              "ON CONFLICT (game_id, player_id, key) DO NOTHING RETURNING " ANSEKAI_ENTRY_COLUMNS,
                              {game_id, player_id, key, value});
    }
    else
    {
        rows = database.query("UPDATE player_data SET value = $4::jsonb, version = version + 1, updated_at = now() "
                              "WHERE game_id = $1 AND player_id = $2 AND key = $3 AND version = $5 RETURNING " ANSEKAI_ENTRY_COLUMNS,
                              {game_id, player_id, key, value, std::to_string(*version)});
    }

    if (rows.empty())
    {
        return Write::VersionConflict;
    }

    entry = entry_from(rows.front());

    if (!ansekai::usage::fits_plan(database, game_id, old_size, size_of(entry)))
    {
        return Write::StorageFull;
    }

    transaction.commit();
    ansekai::rooms::watch::data_changed(game_id, player_id, key, entry.value);

    return Write::Done;
}

/**
 * Delete a value
 */
bool ansekai::data::delete_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                                 std::optional<int64_t> version)
{
    if (auto forwarded = ansekai::data::leases::forward(database, game_id, player_id, "delete", {player_id, key, version ? json(*version) : json(nullptr)}))
    {
        const json &answer = (*forwarded)["answer"];

        return answer.contains("values") && answer["values"].value("1", false);
    }

    ansekai::data::leases::before_access(database, game_id, player_id, true);

    Transaction transaction(database);

    line_up(database, game_id, player_id);

    Value expected = version ? Value(std::to_string(*version)) : std::nullopt;
    bool deleted = !database.query("DELETE FROM player_data WHERE game_id = $1 AND player_id = $2 AND key = $3 "
                                   "AND ($4::bigint IS NULL OR version = $4::bigint) RETURNING key",
                                   {game_id, player_id, key, expected})
                        .empty();

    transaction.commit();

    if (deleted)
    {
        ansekai::rooms::watch::data_changed(game_id, player_id, key, std::nullopt);
    }

    return deleted;
}

/**
 * Add to a number in one step
 */
Write ansekai::data::increment_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                                     const std::string &amount, Entry &entry)
{
    if (auto forwarded = ansekai::data::leases::forward(database, game_id, player_id, "increment", {player_id, key, json::parse(amount)}))
    {
        return forwarded_write(*forwarded, key, entry);
    }

    ansekai::data::leases::before_access(database, game_id, player_id, true);

    Transaction transaction(database);

    if (Write place = take_place(database, game_id, player_id, key); place != Write::Done)
    {
        return place;
    }

    int64_t old_size = saved_size(database, game_id, player_id, key);

    auto rows = database.query("INSERT INTO player_data (game_id, player_id, key, value) VALUES ($1, $2, $3, to_jsonb($4::numeric)) "
                               "ON CONFLICT (game_id, player_id, key) DO UPDATE "
                               "SET value = to_jsonb((player_data.value #>> '{}')::numeric + $4::numeric), "
                               "version = player_data.version + 1, updated_at = now() "
                               "WHERE CASE WHEN jsonb_typeof(player_data.value) = 'number' "
                               "THEN abs((player_data.value #>> '{}')::numeric + $4::numeric) <= " ANSEKAI_MAX_NUMBER " ELSE false END "
                               "RETURNING " ANSEKAI_ENTRY_COLUMNS,
                               {game_id, player_id, key, amount});

    if (rows.empty())
    {
        return Write::NotANumber;
    }

    entry = entry_from(rows.front());

    if (!ansekai::usage::fits_plan(database, game_id, old_size, size_of(entry)))
    {
        return Write::StorageFull;
    }

    transaction.commit();
    ansekai::rooms::watch::data_changed(game_id, player_id, key, entry.value);

    return Write::Done;
}
