#pragma once

#include "ansekai/auth/accounts.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/request.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json.hpp>

#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The gate of the admin side. A session opens it with the password, the code of the app and a code by mail, and it stays open for some hours.
// What does harm in the wrong hands, like taking a server out of the network, asks for all three again: the request is answered with the words of what it
// would do, the panel gets a ticket for exactly this request, and the code that opens the ticket stands in a mail with the same words
namespace ansekai::site::critical
{
    // What a request does, line by line, the first one names it and stands in the subject of the mail. Or the answer the request would get anyway,
    // because what it names isn't there
    using Words = std::expected<std::vector<std::string>, http::Response>;

    // Makes the words of an action from the body of its request, in Turkish or in English. They name the thing itself, not its id
    using Describe = std::function<Words(db::Database &database, const nlohmann::json &body, bool tr)>;

    // The words of a path from the module that knows its things best, in place of the ones in the table. Only before the server runs
    void describe(std::string_view path, Describe words);

    // A text of the request inside the words: one line, at most 200 letters, in quotes, so it never reads like a part of ours
    std::string in_quotes(std::string_view text);

    // Compare the table with the routes that were added. It throws with the name of a route of the admin side that changes something and isn't in the
    // table, so nobody adds one without deciding whether it is critical
    void check_routes(const http::Router &router);

    // Runs before every handler: a critical request goes on only with a ticket and its code in X-Ansekai-Confirm
    http::Guarded guard(const http::Request &request);

    // What the panel learns of the admin side before it is open: what to give for it
    nlohmann::json locked_state(const http::Request &request, const auth::User &admin);

    // Opening and locking the admin side, and asking for the code of a critical action
    void add_routes(http::Router &router);

    // What waits for a code, for whoever runs the server while its mails don't arrive
    struct Waiting
    {
        std::vector<std::string> words;
        std::string account;
        std::string asked_at; // UTC
        std::string code;
        int minutes = 0; // How long it is good
    };

    // A new code for the newest ticket that is open, empty when there is none. The code of its mail is worth nothing after this
    std::optional<Waiting> renew_code(db::Database &database);
} // namespace ansekai::site::critical
