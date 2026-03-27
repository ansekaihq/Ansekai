#include "anteiku/data/data.hpp"

#include "anteiku/usage/usage.hpp"

#include <cctype>

#include <nlohmann/json.hpp>

#include <algorithm>

/**
 * Usings
 */
using anteiku::data::Access;
using anteiku::data::Entry;
using anteiku::data::Rules;
using anteiku::data::Write;
using anteiku::db::Database;
using anteiku::db::DatabaseError;
using anteiku::db::Row;
using anteiku::db::Transaction;
using anteiku::db::Value;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxKeySize = 128;
constexpr int kMaxKeysPerPlayer = 100;
constexpr int kMaxValueDepth = 32;

#define ANTEIKU_ENTRY_COLUMNS "key, value::text, version, to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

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

    // Lock the player and count, two requests can't both take the last place
    bool has_room(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key)
    {
        database.query("SELECT 1 FROM players WHERE id = $1 FOR UPDATE", {player_id});

        auto rows = database.query("SELECT count(*), count(*) FILTER (WHERE key = $3) FROM player_data WHERE game_id = $1 AND player_id = $2",
                                   {game_id, player_id, key});

        return *rows.front()[1] != "0" || std::stoi(*rows.front()[0]) < kMaxKeysPerPlayer;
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
 * Is the text a good key
 */
bool anteiku::data::valid_key(std::string_view key)
{
    return !key.empty() && key.size() <= kMaxKeySize && std::ranges::all_of(key, [](unsigned char letter)
    {
        return std::isalnum(letter) != 0 || letter == '_' || letter == '-' || letter == '.' || letter == ':';
    });
}

/**
 * Can PostgreSQL keep this JSON
 */
bool anteiku::data::storable(const json &value, int depth)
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
bool anteiku::data::known_access(std::string_view name)
{
    return name == "private" || name == "public" || name == "server";
}

/**
 * Read the rules from the settings of the module
 */
Rules anteiku::data::parse_rules(const std::string &settings)
{
    Rules rules;
    json value = json::parse(settings, nullptr, false);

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
std::optional<Entry> anteiku::data::get_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key)
{
    auto rows = database.query("SELECT " ANTEIKU_ENTRY_COLUMNS " FROM player_data WHERE game_id = $1 AND player_id = $2 AND key = $3",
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
std::vector<Entry> anteiku::data::list_entries(Database &database, const std::string &game_id, const std::string &player_id)
{
    auto rows = database.query("SELECT " ANTEIKU_ENTRY_COLUMNS " FROM player_data WHERE game_id = $1 AND player_id = $2 ORDER BY key",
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
Write anteiku::data::set_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                               const std::string &value, std::optional<int64_t> version, Entry &entry)
{
    Transaction transaction(database);

    if (!has_room(database, game_id, player_id, key))
    {
        return Write::TooManyKeys;
    }

    int64_t old_size = saved_size(database, game_id, player_id, key);
    anteiku::db::Rows rows;

    if (!version)
    {
        rows = database.query("INSERT INTO player_data (game_id, player_id, key, value) VALUES ($1, $2, $3, $4::jsonb) "
                              "ON CONFLICT (game_id, player_id, key) DO UPDATE SET value = EXCLUDED.value, "
                              "version = player_data.version + 1, updated_at = now() RETURNING " ANTEIKU_ENTRY_COLUMNS,
                              {game_id, player_id, key, value});
    }
    else if (*version == 0)
    {
        rows = database.query("INSERT INTO player_data (game_id, player_id, key, value) VALUES ($1, $2, $3, $4::jsonb) "
                              "ON CONFLICT (game_id, player_id, key) DO NOTHING RETURNING " ANTEIKU_ENTRY_COLUMNS,
                              {game_id, player_id, key, value});
    }
    else
    {
        rows = database.query("UPDATE player_data SET value = $4::jsonb, version = version + 1, updated_at = now() "
                              "WHERE game_id = $1 AND player_id = $2 AND key = $3 AND version = $5 RETURNING " ANTEIKU_ENTRY_COLUMNS,
                              {game_id, player_id, key, value, std::to_string(*version)});
    }

    if (rows.empty())
    {
        return Write::VersionConflict;
    }

    entry = entry_from(rows.front());

    if (!anteiku::usage::fits_plan(database, game_id, old_size, size_of(entry)))
    {
        return Write::StorageFull;
    }

    transaction.commit();

    return Write::Done;
}

/**
 * Delete a value
 */
bool anteiku::data::delete_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                                 std::optional<int64_t> version)
{
    Value expected = version ? Value(std::to_string(*version)) : std::nullopt;

    return !database.query("DELETE FROM player_data WHERE game_id = $1 AND player_id = $2 AND key = $3 "
                           "AND ($4::bigint IS NULL OR version = $4::bigint) RETURNING key",
                           {game_id, player_id, key, expected})
                .empty();
}

/**
 * Add to a number in one step
 */
Write anteiku::data::increment_entry(Database &database, const std::string &game_id, const std::string &player_id, const std::string &key,
                                     const std::string &amount, Entry &entry)
{
    Transaction transaction(database);

    if (!has_room(database, game_id, player_id, key))
    {
        return Write::TooManyKeys;
    }

    int64_t old_size = saved_size(database, game_id, player_id, key);

    auto rows = database.query("INSERT INTO player_data (game_id, player_id, key, value) VALUES ($1, $2, $3, to_jsonb($4::numeric)) "
                               "ON CONFLICT (game_id, player_id, key) DO UPDATE "
                               "SET value = to_jsonb((player_data.value #>> '{}')::numeric + $4::numeric), "
                               "version = player_data.version + 1, updated_at = now() "
                               "WHERE jsonb_typeof(player_data.value) = 'number' RETURNING " ANTEIKU_ENTRY_COLUMNS,
                               {game_id, player_id, key, amount});

    if (rows.empty())
    {
        return Write::NotANumber;
    }

    entry = entry_from(rows.front());

    if (!anteiku::usage::fits_plan(database, game_id, old_size, size_of(entry)))
    {
        return Write::StorageFull;
    }

    transaction.commit();

    return Write::Done;
}
