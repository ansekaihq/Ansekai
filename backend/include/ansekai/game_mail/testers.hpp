#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>

// The people a developer sends tests to with an address of ours. Each of them said yes to it: a test may hold anything, and a stranger who gets one calls it spam
namespace ansekai::game_mail::testers
{
    // The address of the site, the links lead there
    void set_site(const std::string &public_url);

    // What stands for a mailbox where no address is kept. The same mailbox gives the same text, with or without a +word before the @
    std::string key_of(std::string_view address);

    // Is this the developer or a tester who agreed
    bool may_get(db::Database &database, const std::string &owner_id, const std::string &owner_email, const std::string &address);

    // Where a tester stops the tests, empty for the developer
    std::string leave_link(const std::string &owner_id, const std::string &owner_email, const std::string &address);

    // The testers of a developer, with what is left of their five tests a day
    nlohmann::json list_json(db::Database &database, const std::string &owner_id, const std::string &owner_email);

    // Add /api/mail/testers for the developer and /api/mail/tester behind the links
    void add_routes(http::Router &router);
} // namespace ansekai::game_mail::testers
