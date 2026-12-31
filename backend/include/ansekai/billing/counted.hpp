#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/usage/usage.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Which use has a price: only what was used while payments ran, nothing from before or between
// A server counts use by the month and tells the whole number every time. The main keeps what it saw last of each server and until when. What came on top of it
// counts only when payments ran all that time. So turning payments on or off is one row, and a server that was away tells its part later without making a debt
namespace ansekai::billing::counted
{
    // Payments that run in an environment of Paddle, since when and until they are turned off or moved
    struct Span
    {
        int64_t id = 0;
        std::string environment;
        std::optional<int64_t> started; // Milliseconds since 1970. Empty until every account was measured once, 0 for payments that ran before this was kept
        int64_t created = 0;
        int64_t measured = 0;           // When the numbers of every server were in last
    };

    // How often everybody is measured, not less than once a minute
    void configure(std::chrono::seconds usage_every);

    // The payments that run now, as the use of the accounts follows them
    std::optional<Span> running(db::Database &database);

    // Payments run in this environment now, empty while they are off. Quick, whatever the number of accounts
    void follow(db::Database &database, const std::string &environment);

    // Measure every account when it is time, true when the rules of the accounts change with it: payments started to count, or a server told its part
    bool measure_all(db::Database &database);

    // This server has another name: what is kept of it goes there. Inside the transaction that gives it the name
    void rename(db::Database &database, const std::string &from, const std::string &to);

    // What a server told of a month has no price, and nothing of it gets one later: the admin threw it away, or it is from before the server counted
    void write_off(db::Database &database, const std::string &user_id, const std::string &month, const std::string &server, const usage::Use &use, int64_t told_at);

    // Has use on a server a price when the server had told everything until this moment before it: it counted by then, and the payments that run now ran already
    bool had_price(db::Database &database, const std::string &server, int64_t since);

    // The limits of an account follow in the next round
    void refresh_later(const std::string &user_id);

    // The accounts whose limits have to follow since the last time, each until its refresh went through
    void for_moved(const std::function<void(const std::string &)> &refresh);

    // Measure one account now, before something of it is charged
    void measure_one(db::Database &database, const std::string &user_id);

    // What an account used in a month that has a price in an environment, by server
    std::map<std::string, usage::Use> priced(db::Database &database, const std::string &user_id, const std::string &month, const std::string &environment);

    // The rest of a month, for the limits: they compare everything a server counted with them
    struct Rest
    {
        std::map<std::string, usage::Use> seen;      // Of each server, what the limits read of it
        std::map<std::string, usage::Use> free;      // What of that has no price
        std::map<std::string, usage::Use> with_gone; // What was seen, and on top of it what has a price and is in no row anymore: a server that joined again
                                                     // under its name counts from nothing
        std::map<std::string, usage::Use> waiting; // Servers that didn't tell yet what they counted before payments started, with what has a price there
    };

    Rest rest(db::Database &database, const Span &span, const std::string &user_id, const std::string &month);

    // Did the last rest() of this thread need to know from ScyllaDB which rows of servers that left are still read, inside a transaction: that may take seconds
    // and it wasn't asked. What was made of that is undone, ask_rows() asks outside of the transaction, and the next rest() of the same account has the answer
    bool lacks_rows();
    void ask_rows();

    // The months whose use is still charged: the one that runs and the two before, a rest under a dollar older than that is left
    std::vector<std::string> open_months(db::Database &database);

    // Drop what is kept of months nobody charges anymore
    void forget_closed(db::Database &database);
} // namespace ansekai::billing::counted
