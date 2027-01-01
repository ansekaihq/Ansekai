#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>

// What a main catches up on once it came back out of a copy: what Paddle and the other servers know of the time since. Each part is looked up until it is done,
// the network page shows what came of it, and whatever only a person can decide waits there
namespace ansekai::office::round
{
    // Right after the migrations, before a port opens: an older database under this server is noticed, and mails of before the start rest while no other server
    // says that this one is the main
    void begin(db::Database &database);

    // Ask the other members once a minute and catch up, on the current thread until the stop
    void run(std::stop_token stop);

    // May a server hear of an account now. Not before that server said what it knows, and not while the two differ: the word of the main would take a hold away
    // that was given since the copy
    bool may_tell(db::Database &database, const std::string &user_id, const std::string &server);

    // The database came out of a copy of this moment: new rows get numbers nothing of the time since had, mails that waited there are dropped, charges are held
    // and everything is looked up again. In a transaction of the caller, gives how many mails were dropped
    int64_t catch_up_since(db::Database &database, int64_t copy_at);

    // The same parts of it for a node, without anything of a main
    int64_t renew_numbers(db::Database &database, bool drop_mails);

    // Look everything up again, like after an account came back by hand
    void again(db::Database &database);

    // Whose charge it is that got no answer before the main came back, for the words of a press on the page. Empty when there is none with this number
    std::optional<std::string> account_of_charge(db::Database &database, const std::string &charge);

    void add_routes(http::Router &router);
} // namespace ansekai::office::round
