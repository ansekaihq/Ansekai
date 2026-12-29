#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/ready.hpp"

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>

// Sends the mails of games. One thread has the database: it takes mails, gives them to threads that only talk to mail servers, and writes down how they went.
// So a mail server that takes its time holds no connection of the database, and no mail is sent while a transaction is open
namespace ansekai::game_mail
{
    // Read the test server of the settings, one that leads out of this machine throws
    void configure(const core::Config &config);

    // Put a test in line, it goes to the owner of the game. It shows a template with its samples when one is named, or a mail with a code of a kind like reset.
    // Empty when one of this account waits already
    std::optional<int64_t> add_test(db::Database &database, const std::string &game_id, const std::string &account_id, const std::string &to, const std::string &language,
                                    const std::string &template_id = "", const std::string &codes = "");

    // What became of a test: its state, the stage and the three digits. Empty when there is none
    struct TestState
    {
        std::string state; // waiting, sent, unsure or failed
        std::string stage;
        int code = 0;
    };

    std::optional<TestState> test_state(db::Database &database, const std::string &game_id, int64_t id);

    // The account the codes of a game go out with: the main one, tested, within the plan and not resting for longer than a code lives. Empty when there is none
    std::optional<Sending> code_account(db::Database &database, const std::string &game_id);

    // Put the mail with a code in line, in the transaction of its ticket. The code itself is written into the mail when it goes out and nowhere else
    void add_code(db::Database &database, const std::string &account_id, const std::string &game_id, const std::string &player_id, const std::string &type,
                  const std::string &ticket_hash, const std::string &locale, bool proven, int minutes);

    // Something was put in line, the sender looks now and not within a second
    void wake();

    void run(std::stop_token stop);
} // namespace ansekai::game_mail
