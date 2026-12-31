#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The way of the signed rows of shared.hpp in a network without ScyllaDB. Every server gives its rows to the main, and the main gives it those of the others for
// the accounts that have a game there. What a server says is only taken for accounts with a game on it, and only as much as fits the time (brake.hpp)
namespace ansekai::usage::member_store
{
    // Dollars an hour that the use of one account on one server may grow by, more waits for the admin
    void configure(double dollars_an_hour);

    // Does this server share over the main of its network: it is in one, and there is no ScyllaDB
    bool used();

    // A row as its server signed it
    struct Row
    {
        std::string account;
        std::string kind;
        std::string server;
        std::string body;
        std::string signature;
        int64_t taken_at = 0;             // When the main had it, only the main knows
        std::optional<Use> most = {};     // The largest numbers of a month when the row says less now, the limits count those. The main says them, it writes the limits too
        std::optional<Use> at_most = {};  // For the bill of an account of which the admin threw something away there: no more than this was seen, the server took back the rest
    };

    // The text a server signs for a row, and its signature over it
    std::string signed_text(const std::string &network, const std::string &account, const std::string &kind, const std::string &server, const std::string &body);

    // Keep what this server counted for an account, it goes with the next round. Numbers that are the same as the last time go nowhere
    void tell(const std::string &account, const std::string &kind, nlohmann::json numbers);

    // The rows of the other servers: on the main those it was given, on a node those the main gave last. The limits leave out a server whose first whole round
    // the bill didn't see yet: what it used until then is free, and the rules of the accounts don't know that before
    std::vector<Row> rows_of(db::Database &database, const std::vector<std::string> &accounts, const std::string &kind, bool for_bill);

    // What a round came to
    enum class Outcome
    {
        Silent, // The main doesn't answer
        Heard,
        Alone // The main went back to a release from before this: no server hears the others, each gives every account its whole plan
    };

    // One round of this server: give what changed and take what the others told
    Outcome round(db::Database &database);

    // A node that started again has what it heard before, until the main answers. True once, when there was something
    bool remember(db::Database &database);

    // On the main, now and then: rows nobody needs go, and the admins hear of what waits for them. Also with a ScyllaDB that was set later, rows may still wait then
    void look_after(db::Database &database);

    // What waits for the admin because a server tells more than it should
    struct Apart
    {
        std::string account;
        std::string kind;
        std::string server;
        double dollars = 0; // What a month adds
        int64_t bytes = 0;  // What an account is said to keep, for the kind of saves
        int64_t since = 0;  // The first row that waited
        int64_t heard = 0;  // Until when the server had told everything before that one, 0 when it never did
    };

    // All of it, the oldest first, or one row
    std::vector<Apart> apart(db::Database &database);
    std::optional<Apart> apart(db::Database &database, const std::string &account, const std::string &kind, const std::string &server);

    // The admin decided. The row that waits comes to the others or, of saves, is left alone from now on. It gives the numbers of a month and when they were told, so
    // the bill can take them without a price. Empty when nothing waits there. Inside a transaction of the caller
    struct Decided
    {
        nlohmann::json numbers;
        int64_t told_at = 0;
    };

    std::optional<Decided> decide(db::Database &database, const std::string &account, const std::string &kind, const std::string &server, bool through);

    // Add the route that members give their rows to
    void add_routes(http::Router &router);
} // namespace ansekai::usage::member_store
