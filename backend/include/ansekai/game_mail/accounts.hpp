#pragma once

#include "ansekai/db/database.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The mail accounts a developer connects to a game. Only the signed-in owner reads and changes them, the password never leaves this server again
namespace ansekai::game_mail
{
    struct Account
    {
        std::string id;
        std::string address;
        std::string sender_name;
        std::string host;
        int port = 465;
        std::string username;
        int per_day = 0;
        bool main = false;
        bool tested = false;
        bool over_plan = false; // The plan has fewer addresses, this one waits
        std::string rest_until; // Empty while it doesn't rest
        std::string last_stage;
        int last_code = 0;
        std::string last_error_at;
        std::string last_sent_at;
        int64_t sent_today = 0; // In the last 24 hours
        int64_t waiting = 0;
        bool ready = false;     // An address of ours: no server, no login, and everything about its day is on the main
        std::string reply_to;
        std::string texts_rest_until; // Its mails of code wait, codes go on
    };

    // What the owner typed. An empty password keeps the one that is there, as long as it goes to the same server with the same name
    struct AccountForm
    {
        std::string id; // Empty for a new one
        std::string address;
        std::string sender_name;
        std::string host;
        int port = 0;
        std::string username;
        std::string password;
        int per_day = 0;
    };

    // The accounts of a game, the main one first and then the oldest: that is also the order in which a smaller plan keeps them
    std::vector<Account> accounts(db::Database &database, const std::string &game_id);

    // Save an account, an empty text is done and any other the word for what is wrong. The id of a new one is written into the form
    std::string save_account(db::Database &database, const std::string &game_id, AccountForm &form);

    // Remove an account with the mails that wait for it. The oldest one that was tested is the main one after it
    bool delete_account(db::Database &database, const std::string &game_id, const std::string &id);

    // Make an account the main one
    std::string make_main(db::Database &database, const std::string &game_id, const std::string &id);

    // Forget the logins of a game that goes, a hoster has no use for them any more
    void forget_logins(db::Database &database, const std::string &game_id);

    // The password of an account for the server it was saved for, empty when it doesn't open or belongs to another server
    std::optional<std::string> login_of(const std::string &account_id, const std::string &host, int port, const std::string &username, const std::string &sealed);

    // How many accounts the plan has for one game
    int most_accounts(const std::string &plan);
} // namespace ansekai::game_mail
