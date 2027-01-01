#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What was paid between the copy a main came out of and now: only Paddle knows. Until all of it is written down here nothing is charged, or a week that was
// paid already would be paid twice
namespace ansekai::billing::catch_up
{
    // A charge of use above a plan as Paddle has it
    struct Paid
    {
        std::string transaction;
        std::string subscription;
        std::string customer;
        std::string created_at;
        int64_t cents = 0;                      // What was asked for, before tax
        std::map<std::string, int64_t> months;  // Empty when a line doesn't say its month
        std::optional<int64_t> charge;          // Its number here and the number of the office it was sent under, charges of before 1.27.0 don't have them
        int64_t office = 1;
    };

    // Read a transaction of Paddle. Nothing when it isn't a charge of use, or when it took no money and never will
    std::optional<Paid> paid_of(const nlohmann::json &transaction);

    // The month in the words of a line, "Use above the Studio plan in December 2026" is 2026-12. Empty when there is none
    std::string month_in(std::string_view words);

    // The words of a line and what goes along with it, so paid_of() reads it back
    std::string words_of(const std::string &plan, const std::string &month);
    nlohmann::json mark_of(int64_t charge, int64_t office, const std::string &month);

    // A charge as it stands here
    struct Kept
    {
        int64_t id = 0;
        std::string subscription; // Empty until it was sent
        std::string transaction;
        std::string status;
        int64_t cents = 0;
        int64_t office = 1;
    };

    // Which of the charges of an account a payment is: the one it names, or the oldest one of the same amount that has no payment. Nothing when it was made after
    // the copy
    std::optional<int64_t> same_charge(const std::vector<Kept> &charges, const Paid &paid);

    enum class Written
    {
        Known,  // It is one of the charges here
        New,    // Nobody here knew of it
        Unclear // Nor for which month it was, nothing is written
    };

    // Write a payment down as the charge it is
    Written write_down(db::Database &database, const std::string &user_id, const Paid &paid);

    // Is nothing charged now. Read once at the start and after every change, quick
    bool held();
    void read(db::Database &database);

    // Does nobody know yet which subscriptions were bought since the copy: a second one could be sold to somebody who has one
    bool buying_rests();

    // What came of one look. Lines are for the network page, each says what it is about in kind
    struct Found
    {
        bool done = false;       // Everything was asked and written down, it isn't looked up again by itself
        bool unclear = false;    // Something only a person can decide stays, nothing is charged until the admin said so
        std::string problem;     // Why it isn't done
        nlohmann::json lines = nlohmann::json::array();
    };

    // The events of Paddle since the copy, through the same function as those that come by themselves. Accounts and customers that were made since come back first
    Found events(db::Database &database, int64_t since);

    // The charges of use since the copy, those that aren't here are written down as paid
    Found charges(db::Database &database, int64_t since);

    // Everything was compared, or the admin looked at what wasn't: charges go out again
    void let_go(db::Database &database);

    // Send a charge again that got no answer before the main came back. Only the admin knows that the machine of before is off. False when there is none
    bool send_again(db::Database &database, int64_t charge);
} // namespace ansekai::billing::catch_up
