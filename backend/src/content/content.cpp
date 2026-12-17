#include "ansekai/content/content.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <set>

/**
 * Usings
 */
using ansekai::content::Bundle;
using ansekai::content::Publish;
using ansekai::content::Save;
using ansekai::db::Database;
using ansekai::db::Row;
using ansekai::db::Transaction;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxKeySize = 128;
constexpr std::size_t kMaxLanguageSize = 20;
constexpr std::size_t kEtagSize = 32;

namespace
{
    std::string lower(std::string_view text)
    {
        std::string result(text);

        std::ranges::transform(result, result.begin(), [](unsigned char letter) { return std::tolower(letter); });

        return result;
    }

    // en for en-US, the part before the first dash
    std::string base_of(std::string_view language)
    {
        return lower(language.substr(0, language.find('-')));
    }

    // Does the value fit the type of its config
    bool fits(std::string_view type, const json &value)
    {
        if (type == "bool")
        {
            return value.is_boolean();
        }

        if (type == "int")
        {
            return value.is_number_integer();
        }

        if (type == "float")
        {
            return value.is_number() && std::isfinite(value.get<double>());
        }

        if (type == "string")
        {
            return value.is_string();
        }

        return !value.is_null();
    }

    // Lock the settings of the game, they are made with the defaults the first time
    void lock_settings(Database &database, const std::string &game_id)
    {
        database.query("INSERT INTO content_settings (game_id) VALUES ($1) ON CONFLICT (game_id) DO NOTHING", {game_id});
        database.query("SELECT 1 FROM content_settings WHERE game_id = $1 FOR UPDATE", {game_id});
    }

    Save check_texts(const json &texts)
    {
        if (texts.is_null())
        {
            return Save::Done;
        }

        if (!texts.is_object())
        {
            return Save::InvalidValue;
        }

        for (const auto &[key, values] : texts.items())
        {
            if (!ansekai::content::valid_key(key))
            {
                return Save::InvalidKey;
            }

            if (values.is_null())
            {
                continue;
            }

            if (!values.is_object())
            {
                return Save::InvalidValue;
            }

            for (const auto &[language, text] : values.items())
            {
                if (!ansekai::content::valid_language(language))
                {
                    return Save::InvalidLanguage;
                }

                if (!text.is_null() && !text.is_string())
                {
                    return Save::InvalidValue;
                }

                if (text.is_string() && text.get_ref<const std::string &>().size() > ansekai::content::kMaxTextSize)
                {
                    return Save::TooLarge;
                }
            }
        }

        return Save::Done;
    }

    Save check_config(const json &config)
    {
        if (config.is_null())
        {
            return Save::Done;
        }

        if (!config.is_object())
        {
            return Save::InvalidValue;
        }

        for (const auto &[key, item] : config.items())
        {
            if (!ansekai::content::valid_key(key))
            {
                return Save::InvalidKey;
            }

            if (item.is_null())
            {
                continue;
            }

            auto type = item.is_object() ? item.find("type") : item.end();
            auto value = item.is_object() ? item.find("value") : item.end();

            if (type == item.end() || value == item.end() || !type->is_string() || !ansekai::content::known_type(type->get<std::string>()) ||
                !fits(type->get<std::string>(), *value))
            {
                return Save::InvalidValue;
            }

            if (value->dump().size() > ansekai::content::kMaxConfigSize)
            {
                return Save::TooLarge;
            }
        }

        return Save::Done;
    }

    // The new list of languages, empty when it is wrong
    std::optional<std::vector<std::string>> read_languages(const json &languages)
    {
        if (!languages.is_array() || languages.empty() || languages.size() > ansekai::content::kMaxLanguages)
        {
            return std::nullopt;
        }

        std::vector<std::string> list;
        std::set<std::string> seen;

        for (const json &language : languages)
        {
            if (!language.is_string() || !ansekai::content::valid_language(language.get<std::string>()) || !seen.insert(lower(language.get<std::string>())).second)
            {
                return std::nullopt;
            }

            list.push_back(language.get<std::string>());
        }

        return list;
    }

    // A text array of PostgreSQL, the languages are checked so they need no quotes
    std::string pg_array(const std::vector<std::string> &items)
    {
        std::string text = "{";

        for (const std::string &item : items)
        {
            text += (text.size() > 1 ? "," : "") + item;
        }

        return text + "}";
    }

    std::vector<std::string> split_array(const std::string &text)
    {
        std::vector<std::string> items;
        std::string_view rest = std::string_view(text).substr(1, text.size() - 2);

        while (!rest.empty())
        {
            std::size_t comma = rest.find(',');

            items.emplace_back(rest.substr(0, comma));
            rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
        }

        return items;
    }
} // namespace

namespace
{
    // What Content of a game keeps, as the triggers of the database count it
    int64_t content_bytes(Database &database, const std::string &game_id)
    {
        auto rows = database.query("SELECT content_bytes FROM game_storage WHERE game_id = $1", {game_id});

        return rows.empty() ? 0 : std::stoll(*rows.front()[0]);
    }
} // namespace

/**
 * Is the text a good key
 */
bool ansekai::content::valid_key(std::string_view key)
{
    return !key.empty() && key.size() <= kMaxKeySize && std::isalnum(static_cast<unsigned char>(key.front())) &&
           std::ranges::all_of(key, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || letter == '_' || letter == '.' || letter == '-'; });
}

/**
 * Is the text a good language
 */
bool ansekai::content::valid_language(std::string_view language)
{
    if (language.empty() || language.size() > kMaxLanguageSize)
    {
        return false;
    }

    std::string_view base = language.substr(0, language.find('-'));

    if (base.size() < 2 || base.size() > 3 || !std::ranges::all_of(base, [](char letter) { return letter >= 'a' && letter <= 'z'; }))
    {
        return false;
    }

    std::string_view rest = language.substr(base.size());

    while (!rest.empty())
    {
        rest.remove_prefix(1);

        std::size_t dash = rest.find('-');
        std::string_view part = rest.substr(0, dash);

        if (part.size() < 2 || part.size() > 8 || !std::ranges::all_of(part, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)); }))
        {
            return false;
        }

        rest = dash == std::string_view::npos ? std::string_view() : rest.substr(dash);
    }

    return true;
}

/**
 * Is the text a type of config
 */
bool ansekai::content::known_type(std::string_view type)
{
    return type == "bool" || type == "int" || type == "float" || type == "string" || type == "json";
}

/**
 * The draft and the versions of a game
 */
json ansekai::content::draft(Database &database, const std::string &game_id)
{
    auto settings = database.query("SELECT languages::text, default_language, live_version, changed FROM content_settings WHERE game_id = $1", {game_id});
    json texts = json::array();
    json config = json::array();
    json versions = json::array();
    int live = settings.empty() ? 0 : std::stoi(*settings.front()[2]);

    for (const Row &row : database.query("SELECT key, \"values\"::text FROM content_texts WHERE game_id = $1 ORDER BY key", {game_id}))
    {
        texts.push_back({{"key", *row[0]}, {"values", json::parse(*row[1])}});
    }

    for (const Row &row : database.query("SELECT key, type, value::text FROM content_config WHERE game_id = $1 ORDER BY key", {game_id}))
    {
        config.push_back({{"key", *row[0]}, {"type", *row[1]}, {"value", json::parse(*row[2])}});
    }

    for (const Row &row : database.query("SELECT version, texts, config, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
                                         "FROM content_versions WHERE game_id = $1 ORDER BY version DESC",
                                         {game_id}))
    {
        int version = std::stoi(*row[0]);

        versions.push_back({{"version", version}, {"texts", std::stoi(*row[1])}, {"config", std::stoi(*row[2])}, {"createdAt", *row[3]}, {"live", version == live}});
    }

    return {{"languages", settings.empty() ? json::array({"en"}) : json(split_array(*settings.front()[0]))},
            {"defaultLanguage", settings.empty() ? "en" : *settings.front()[1]},
            {"liveVersion", live},
            {"changed", !settings.empty() && *settings.front()[3] == "t"},
            {"texts", texts},
            {"config", config},
            {"versions", versions}};
}

/**
 * Change the draft
 */
Save ansekai::content::save(Database &database, const std::string &game_id, const json &texts, const json &config, const json &languages,
                            const json &default_language)
{
    if (Save checked = check_texts(texts); checked != Save::Done)
    {
        return checked;
    }

    if (Save checked = check_config(config); checked != Save::Done)
    {
        return checked;
    }

    std::optional<std::vector<std::string>> list;

    if (!languages.is_null())
    {
        list = read_languages(languages);

        if (!list)
        {
            return Save::InvalidLanguage;
        }
    }

    if (!default_language.is_null() && (!default_language.is_string() || !valid_language(default_language.get<std::string>())))
    {
        return Save::InvalidLanguage;
    }

    Transaction transaction(database);

    lock_settings(database, game_id);

    int64_t before = content_bytes(database, game_id);

    if (list || !default_language.is_null())
    {
        auto row = database.query("SELECT languages::text, default_language FROM content_settings WHERE game_id = $1", {game_id}).front();
        std::vector<std::string> now = list.value_or(split_array(*row[0]));
        std::string chosen = default_language.is_string() ? default_language.get<std::string>() : *row[1];

        // A default that left the list is refused when it was named, otherwise the first language takes its place
        if (std::ranges::find(now, chosen) == now.end())
        {
            if (default_language.is_string())
            {
                return Save::InvalidLanguage;
            }

            chosen = now.front();
        }

        database.query("UPDATE content_settings SET languages = $2::text[], default_language = $3 WHERE game_id = $1", {game_id, pg_array(now), chosen});
    }

    if (texts.is_object() && !texts.empty())
    {
        std::string patch = texts.dump();

        database.query("DELETE FROM content_texts WHERE game_id = $1 AND key IN (SELECT key FROM jsonb_each($2::jsonb) WHERE value = 'null'::jsonb)", {game_id, patch});
        // A language set to null replaces the old text with null first, then every null goes
        database.query("INSERT INTO content_texts (game_id, key, \"values\") SELECT $1, key, value FROM jsonb_each($2::jsonb) WHERE jsonb_typeof(value) = 'object' "
                       "ON CONFLICT (game_id, key) DO UPDATE SET \"values\" = content_texts.\"values\" || EXCLUDED.\"values\", updated_at = now()",
                       {game_id, patch});
        database.query("UPDATE content_texts SET \"values\" = jsonb_strip_nulls(\"values\") WHERE game_id = $1 AND key IN (SELECT key FROM jsonb_each($2::jsonb))",
                       {game_id, patch});
    }

    if (config.is_object() && !config.empty())
    {
        std::string patch = config.dump();

        database.query("DELETE FROM content_config WHERE game_id = $1 AND key IN (SELECT key FROM jsonb_each($2::jsonb) WHERE value = 'null'::jsonb)", {game_id, patch});
        database.query("INSERT INTO content_config (game_id, key, type, value) SELECT $1, key, value ->> 'type', value -> 'value' FROM jsonb_each($2::jsonb) "
                       "WHERE jsonb_typeof(value) = 'object' ON CONFLICT (game_id, key) DO UPDATE SET type = EXCLUDED.type, value = EXCLUDED.value, updated_at = now()",
                       {game_id, patch});
    }

    auto counts = database.query("SELECT (SELECT count(*) FROM content_texts WHERE game_id = $1), (SELECT count(*) FROM content_config WHERE game_id = $1)", {game_id}).front();

    if (std::stoi(*counts[0]) > kMaxTexts || std::stoi(*counts[1]) > kMaxConfig)
    {
        return Save::TooManyKeys;
    }

    // The triggers counted the change already, a draft that grew must fit the plan
    if (!ansekai::usage::fits_plan(database, game_id, before, content_bytes(database, game_id)))
    {
        return Save::StorageFull;
    }

    database.query("UPDATE content_settings SET changed = true WHERE game_id = $1", {game_id});
    transaction.commit();

    return Save::Done;
}

/**
 * Freeze the draft into a new version
 */
Publish ansekai::content::publish(Database &database, const std::string &game_id, int &version)
{
    Transaction transaction(database);

    lock_settings(database, game_id);

    int64_t before = content_bytes(database, game_id);
    auto settings = database.query("SELECT languages::text, default_language FROM content_settings WHERE game_id = $1", {game_id}).front();
    std::vector<std::string> languages = split_array(*settings[0]);
    const std::string &fallback = *settings[1];
    auto texts = database.query("SELECT key, \"values\"::text FROM content_texts WHERE game_id = $1", {game_id});
    auto values = database.query("SELECT key, value::text FROM content_config WHERE game_id = $1", {game_id});

    if (texts.empty() && values.empty())
    {
        return Publish::Empty;
    }

    json config = json::object();

    for (const Row &row : values)
    {
        config[*row[0]] = json::parse(*row[1]);
    }

    std::vector<json> parsed;

    parsed.reserve(texts.size());

    for (const Row &row : texts)
    {
        parsed.push_back(json::parse(*row[1]));
    }

    version = std::stoi(*database.query("UPDATE content_settings SET last_version = last_version + 1 WHERE game_id = $1 RETURNING last_version", {game_id}).front()[0]);

    database.query("INSERT INTO content_versions (game_id, version, default_language, texts, config) VALUES ($1, $2, $3, $4, $5)",
                   {game_id, std::to_string(version), fallback, std::to_string(texts.size()), std::to_string(values.size())});

    for (const std::string &language : languages)
    {
        json bundle_texts = json::object();

        for (std::size_t index = 0; index < texts.size(); index++)
        {
            // A text missing in this language shows the one of the default language, a key in neither is left out
            auto own = parsed[index].find(language);
            auto other = parsed[index].find(fallback);

            if (own != parsed[index].end())
            {
                bundle_texts[*texts[index][0]] = *own;
            }
            else if (other != parsed[index].end())
            {
                bundle_texts[*texts[index][0]] = *other;
            }
        }

        std::string body = json{{"version", version}, {"language", language}, {"texts", bundle_texts}, {"config", config}}.dump();

        if (body.size() > kMaxBundleSize)
        {
            return Publish::TooLarge;
        }

        database.query("INSERT INTO content_bundles (game_id, version, language, body, etag) VALUES ($1, $2, $3, $4, $5)",
                       {game_id, std::to_string(version), language, body, ansekai::auth::sha256_hex(body).substr(0, kEtagSize)});
    }

    database.query("UPDATE content_settings SET live_version = $2, changed = false WHERE game_id = $1", {game_id, std::to_string(version)});
    database.query("DELETE FROM content_versions WHERE game_id = $1 AND version <= $2", {game_id, std::to_string(version - kKeptVersions)});

    // The versions that went out make room first, then the new one must fit the plan
    if (!ansekai::usage::fits_plan(database, game_id, before, content_bytes(database, game_id)))
    {
        return Publish::StorageFull;
    }

    transaction.commit();

    return Publish::Done;
}

/**
 * Make an older version live again
 */
Publish ansekai::content::rollback(Database &database, const std::string &game_id, int version)
{
    Transaction transaction(database);

    lock_settings(database, game_id);

    if (database.query("SELECT 1 FROM content_versions WHERE game_id = $1 AND version = $2", {game_id, std::to_string(version)}).empty())
    {
        return Publish::NoSuchVersion;
    }

    // The draft stays as it was, it now differs from what is live
    database.query("UPDATE content_settings SET live_version = $2, changed = true WHERE game_id = $1", {game_id, std::to_string(version)});
    transaction.commit();

    return Publish::Done;
}

/**
 * Delete a version that isn't live
 */
Publish ansekai::content::delete_version(Database &database, const std::string &game_id, int version)
{
    Transaction transaction(database);

    lock_settings(database, game_id);

    if (database.query("SELECT 1 FROM content_settings WHERE game_id = $1 AND live_version = $2", {game_id, std::to_string(version)}).size() == 1)
    {
        return Publish::Live;
    }

    if (database.query("DELETE FROM content_versions WHERE game_id = $1 AND version = $2 RETURNING 1", {game_id, std::to_string(version)}).empty())
    {
        return Publish::NoSuchVersion;
    }

    transaction.commit();

    return Publish::Done;
}

/**
 * The live version in the language of a client
 */
std::optional<Bundle> ansekai::content::live_bundle(Database &database, const std::string &game_id, std::string_view language, std::string_view known_etag)
{
    auto rows = database.query("SELECT b.language, b.etag, v.default_language, v.version FROM content_settings s "
                               "JOIN content_versions v ON v.game_id = s.game_id AND v.version = s.live_version "
                               "JOIN content_bundles b ON b.game_id = v.game_id AND b.version = v.version WHERE s.game_id = $1",
                               {game_id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    std::string wanted = lower(language);
    std::string base = base_of(language);
    const Row *same = nullptr;
    const Row *same_base = nullptr;
    const Row *of_base = nullptr;
    const Row *fallback = nullptr;

    for (const Row &row : rows)
    {
        std::string name = lower(*row[0]);

        same = !same && name == wanted ? &row : same;
        same_base = !same_base && name == base ? &row : same_base;
        of_base = !of_base && !base.empty() && base_of(name) == base ? &row : of_base;
        fallback = *row[0] == *row[2] ? &row : fallback;
    }

    const Row *chosen = same ? same : same_base ? same_base : of_base ? of_base : fallback ? fallback : &rows.front();
    Bundle bundle = {*(*chosen)[0], *(*chosen)[1], ""};

    if (bundle.etag != known_etag)
    {
        auto body = database.query("SELECT body FROM content_bundles WHERE game_id = $1 AND version = $2 AND language = $3", {game_id, *(*chosen)[3], bundle.language});

        bundle.body = body.empty() ? "" : *body.front()[0];
    }

    return bundle;
}
