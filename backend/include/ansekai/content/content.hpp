#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// Texts in many languages and remote config of a game: the panel edits a draft, a publish freezes it into a version,
// and every game client gets the live version of its language in one answer that it keeps until the version changes
namespace ansekai::content
{
    inline constexpr int kMaxTexts = 5000;
    inline constexpr int kMaxConfig = 500;
    inline constexpr std::size_t kMaxLanguages = 50;
    inline constexpr std::size_t kMaxTextSize = 4 * 1024;
    inline constexpr std::size_t kMaxConfigSize = 16 * 1024;
    inline constexpr std::size_t kMaxBundleSize = 2 * 1024 * 1024; // One language of a version, what a game downloads at most
    inline constexpr int kKeptVersions = 50;                       // Older ones go at a publish, the live one always stays

    enum class Save
    {
        Done,
        InvalidKey,
        InvalidLanguage,
        InvalidValue, // A text that isn't text, or a config value that doesn't fit its type
        TooLarge,
        TooManyKeys,
        StorageFull // The draft grew past the cloud saves of the plan, Content counts in them like Player Data
    };

    enum class Publish
    {
        Done,
        Empty,    // Nothing to publish yet
        TooLarge, // A language came out bigger than kMaxBundleSize
        NoSuchVersion,
        Live,       // The live version can't be deleted
        StorageFull // The bundles of the new version don't fit the cloud saves of the plan
    };

    // What a game client gets
    struct Bundle
    {
        std::string language; // The one it got, not always the one it asked for
        std::string etag;
        std::string body; // JSON with version, language, texts and config, empty when the client already has this etag
    };

    // Is the text a good key of a text or a config value
    bool valid_key(std::string_view key);

    // Is the text a good language, like en, tr or pt-BR
    bool valid_language(std::string_view language);

    // Is the text a type of config
    bool known_type(std::string_view type);

    // The draft, the versions and which one is live, for the panel
    nlohmann::json draft(db::Database &database, const std::string &game_id);

    // Change the draft in one step, nothing changes if one part is wrong
    // texts: {key: {language: text or null}} or {key: null} to delete it, a language set to null deletes only that one
    // config: {key: {type, value}} or {key: null}, languages: the list and default_language: one of them, both may be missing
    Save save(db::Database &database, const std::string &game_id, const nlohmann::json &texts, const nlohmann::json &config,
              const nlohmann::json &languages, const nlohmann::json &default_language);

    // Freeze the draft into a new version and make it live, version gets its number
    Publish publish(db::Database &database, const std::string &game_id, int &version);

    // Make an older version live again
    Publish rollback(db::Database &database, const std::string &game_id, int version);

    // Delete a version that isn't live
    Publish delete_version(db::Database &database, const std::string &game_id, int version);

    // The live version of a game in the language the client asked for: the same language, then its base like tr for tr-TR,
    // then any of the same base, then the default one. Empty while nothing was published
    // The body is only read when known_etag isn't the one of the answer, most starts of a game end there
    std::optional<Bundle> live_bundle(db::Database &database, const std::string &game_id, std::string_view language, std::string_view known_etag);
} // namespace ansekai::content
