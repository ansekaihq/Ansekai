#pragma once

#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>

// What is new in the numbers a server tells of an account, and whether that has a price. Without the database and without a clock, so each rule has a test of
// its own. Moments are in milliseconds since 1970
namespace ansekai::billing::steps
{
    // The servers as the bill knows them. The main is one of them, under its own name: another main reads the same rows
    struct Servers
    {
        std::string here;                                   // The name of the main
        std::map<std::string, int64_t> until;               // Until when each told everything it counted, as of the last time everybody was measured
        std::map<std::string, int64_t> joined;              // When each became a member, a server that is out isn't in it
        std::set<std::string> again;                        // Names that had a server before the one of now
        std::optional<std::set<std::string>> counting = {}; // In a network that shares over its main the servers whose first whole round was seen, what they told until
                                                            // then is free. Empty with ScyllaDB, every server counts there from the start

        // Until when everything of a server is known. A member that joined later than it was heard had nothing before
        int64_t known(const std::string &server) const;

        // The same for the membership before the one of now, 0 when only the one of now told something
        int64_t told_before(const std::string &server) const;

        bool counts(const std::string &server) const;
    };

    // Payments that run
    struct Paid
    {
        std::string environment;
        std::optional<int64_t> started; // Empty until every account was measured once, 0 for payments that ran before this was kept
        int64_t margin = 0;             // Clocks of servers differ a little, and use waits some seconds in memory before its server tells it: the others count from this
                                        // long after the start
    };

    // What is kept of a server for an account in a month
    struct Kept
    {
        usage::Use seen;
        int64_t seen_at = 0;
        nlohmann::json counted = nlohmann::json::object(); // What has a price, by environment
        std::optional<int64_t> joined;                     // When the membership began that the numbers are of, 0 for one that is over. Empty in rows 1.19.0 wrote
    };

    // Is it the same membership. Nobody is forgotten and in the network again within a second, a moment that was copied may have lost its fractions
    bool same_membership(int64_t one, int64_t other);

    // The membership the numbers of a server are of, 0 when it is over: only a rest of them may be new then
    int64_t membership_of(const Servers &servers, const std::string &server, const usage::Told &told);
    int64_t membership_of(const Servers &servers, const std::string &server, const Kept &kept);

    // What an account used on a server on top of what is kept
    struct Step
    {
        usage::Use more;
        bool begins = false; // The first numbers of a membership: it counts from nothing, whatever is kept of the one before
        bool late = false;   // Older than what is kept, or than the server that signs nothing yet: it says nothing
    };

    Step step_of(const Servers &servers, const std::string &server, const std::optional<Kept> &kept, const usage::Told &told);

    // Does what a server counted since a moment have a price
    bool has_price(const Paid &paid, const Servers &servers, const std::string &server, int64_t since);

    // What is kept once a server told this, with what is new of it in the environment that is paid. The month began at a moment before which nothing of it was used
    Kept count(const Servers &servers, const std::string &server, const std::optional<Kept> &before, const usage::Told &told, int64_t month_start, const Paid &paid);

    // Releases before this kept the main under an empty name, and one it goes back to reads and writes only that row. So the empty name stays beside the real one:
    // what was seen, and nothing that has a price. Going back charges nothing again, and what such a release counted there comes to the real name later
    Kept unnamed(const Kept &named);

    // The row of the main out of the two. The unnamed one says of which server it is: another main leaves it alone
    std::optional<Kept> fold(const std::optional<Kept> &named, const std::optional<Kept> &unnamed, int64_t joined);

    // Does the unnamed row have something the named one lacks, or doesn't say yet whose it is
    bool to_fold(const Kept &unnamed, int64_t joined);

    // A server got a new name in the middle of a month: its row goes there. When the name had another server before, what that one used stays on the bill
    Kept renamed(const Kept &server, const std::optional<Kept> &before);
} // namespace ansekai::billing::steps
