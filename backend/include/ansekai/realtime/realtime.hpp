#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/realtime/hub.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ansekai::realtime
{
    // Who reaches a path from a game client, the panel reaches everything
    enum class Access
    {
        Public,  // Everyone with the game key reads
        Players, // Signed in players read
        Shared,  // Signed in players read and write
        Server   // Clients don't see it
    };

    struct Rules
    {
        Access default_access = Access::Public;
        std::map<std::string, Access> paths;

        // Get the access of a path, the closest rule above it decides
        Access access_of(std::string_view path) const;
    };

    struct Node
    {
        std::string path;
        std::string value; // JSON
        int64_t version = 0; // The revision of the game when it was written, it never goes back
        std::string updated_at;
    };

    // One line of the panel, a part of a path can hold a value, more paths or both
    struct Child
    {
        std::string name;
        int64_t paths = 0; // Paths at or under it
        std::optional<Node> node;
    };

    struct Change
    {
        int64_t revision = 0;
        std::string path;
        std::optional<std::string> value; // Empty means that the path was deleted
    };

    struct Missed
    {
        int64_t revision = 0;
        bool reset = false; // Too much was missed, the client has to read again
        std::vector<Change> changes;
    };

    enum class Write
    {
        Done,
        VersionConflict,
        TooManyPaths,
        StorageFull // The cloud saves of the plan are full
    };

    // Is the text a good path, like config/version
    bool valid_path(std::string_view path);

    // Is the text a good access name
    bool known_access(std::string_view name);

    // Read the rules from the settings of the module, unknown values fall back to public
    Rules parse_rules(const std::string &settings);

    // Get who hears the changes of a path
    Reader reader_of(Access access);

    // Get the text that goes to listeners
    std::string change_text(const Change &change);

    // Get one value, empty means that the path has no value
    std::optional<Node> get_node(db::Database &database, const std::string &game_id, const std::string &path);

    // Get the values at and under a path in order, empty prefix means all of them
    std::vector<Node> list_nodes(db::Database &database, const std::string &game_id, const std::string &prefix, const std::string &after, int limit);

    // Get the next level under a path for the panel
    std::vector<Child> list_children(db::Database &database, const std::string &game_id, const std::string &prefix);

    // Write a value, with a version it only goes through if nobody wrote since, version zero means that the path must not exist
    Write set_node(db::Database &database, const std::string &game_id, const std::string &path, const std::string &value, std::optional<int64_t> version, Node &node);

    // Delete a value, empty means that the path isn't there or the version is old
    std::optional<int64_t> delete_node(db::Database &database, const std::string &game_id, const std::string &path, std::optional<int64_t> version);

    // Get the revision of a game
    int64_t current_revision(db::Database &database, const std::string &game_id);

    // Get the changes after a revision
    Missed missed_changes(db::Database &database, const std::string &game_id, int64_t since);
} // namespace ansekai::realtime
