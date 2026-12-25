#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// What accounts use on every server of the network, in ScyllaDB. Each server writes rows of its own and signs them with its member key: the bill and the
// limits count on them, and whoever reaches ScyllaDB could write anything there. A row that isn't of a member and signed by it says nothing
namespace ansekai::usage::shared
{
    // What the account keeps on a server; the other kinds are months like 2026-12
    inline constexpr const char *kSaves = "saves";

    // The row of a server about itself, under an id no account has: until when it told the months of every account
    inline constexpr const char *kEverybody = "00000000-0000-0000-0000-000000000000";
    inline constexpr const char *kTold = "told";

    // What a server told. One that joined again under its name after the admin forgot it counts from nothing, a row from before that is of an ended membership
    struct Row
    {
        nlohmann::json numbers;
        bool ended = false; // Signed with a key of a membership that is over
        int64_t joined = 0; // When the membership began that is there now, in milliseconds since 1970
    };

    // What the other servers told of an account, by their name
    using Heard = std::map<std::string, Row>;

    // Tell what this server counted for an account, the whole numbers every time. False when ScyllaDB didn't answer
    bool tell(const std::string &account, const std::string &kind, nlohmann::json numbers);

    // What the others told of these accounts, empty when ScyllaDB didn't answer
    std::optional<std::map<std::string, Heard>> heard(const std::vector<std::string> &accounts, const std::string &kind);

    // Does this member run a build from before rows were signed: its old rows are read, until it is updated. One that went back to such a build
    // still has the signed rows it wrote last, they are part of what the old ones say and never come on top
    bool from_before(const std::string &member);

    // And did it write a row of this moment itself, in milliseconds since 1970, and not one that had its name before it
    bool from_before(const std::string &member, double at);

    // Is there any such member
    bool any_before();

    // The members whose build gossip told since this server started. Until then nobody knows which of the rows of one count
    std::set<std::string> known_builds();

    // A number of a row, nothing below zero and none for what isn't one
    double number(const nlohmann::json &numbers, const char *name);
    double number(const std::optional<std::string> &column);
} // namespace ansekai::usage::shared
