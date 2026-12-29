#pragma once

#include "ansekai/auth/plans.hpp"
#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Changes of the table plans. Each is a transaction of its own that holds the row of the plan, and reads the plans into memory again at its end. Inside the
// transaction of a caller it leaves that to the caller: load_plans() after the commit, memory never shows what may still be undone
namespace ansekai::auth::plan_store
{
    // A checkout that stood open when a plan was stopped still ends well this long, so a plan that was sold isn't deleted before that
    inline constexpr std::chrono::hours kCheckoutFor(24);

    // Living plans at most, the pages show them beside each other
    inline constexpr std::size_t kMostPlans = 8;

    // Why a change didn't happen, in the words the admin side answers with. more has what belongs to the word, like the field of a limit out of its range
    struct Refusal
    {
        int status;
        std::string error;
        nlohmann::json more = nlohmann::json::object();
    };

    // Empty when the change is done
    using Outcome = std::optional<Refusal>;

    // Who has a plan now or will have it
    struct Use
    {
        int64_t accounts = 0;           // Have it now
        std::vector<std::string> names; // Five of those counted here at most, the ones that have it first
        int64_t subscriptions = 0;      // Not canceled for good, one that is paused can start again
        int64_t gifts = 0;              // Of accounts, those that begin later too, and gifts for jams that aren't handed out yet
        int64_t requests = 0;           // Wait for the admin

        bool any() const;
        nlohmann::json json() const;
    };

    // Subscriptions of production always count, those of the sandbox only while it runs: nobody hears of the end of a test after that
    Use use_of(db::Database &database, const std::string &id, std::string_view environment);

    // Did anybody ever have the plan, or could have it soon. Solo, studio and live count as had: servers of other builds have their limits built in
    bool ever_used(db::Database &database, const std::string &id);

    // Hold a plan for the rest of the transaction before it is given to somebody, false when it is gone. A delete waits for whoever holds it and then finds what they
    // gave, and whoever comes after a delete gets no plan that nobody shows any more
    bool hold(db::Database &database, const std::string &id);

    // A new plan with a new id. It is sold from now on unless `stopped` says something
    // invalid_id, id_taken, invalid_name, name_taken, invalid_note, invalid_cents, invalid_limits with its field, too_many_plans
    Outcome create(db::Database &database, const Plan &plan);

    // The words of a plan and whether the site puts it forward, one plan at most is. These can change at any time, only the name of solo is fixed
    Outcome change(db::Database &database, const std::string &id, const std::string &name, const std::string &note_en, const std::string &note_tr, bool featured);

    // The limits and the price of the plan with this id, everything else of it is left out. 409 plan_used once anybody had it: the bill reads them for months that are over
    Outcome change_limits(db::Database &database, const Plan &plan);

    // Nobody new buys a stopped plan, whoever has it keeps it. Solo is never stopped
    Outcome stop(db::Database &database, const std::string &id);
    Outcome sell(db::Database &database, const std::string &id);

    // Take a stopped plan away, its row stays for the bills. The words are plan_in_use with who has it, and plan_sold_lately with the time from which on it can go,
    // null while it is still sold
    Outcome remove(db::Database &database, const std::string &id, std::string_view environment);

    // A plan as a server of the network hears it with an account: plan_json with its budgets. Only plans that aren't part of the build go along
    std::optional<nlohmann::json> definition(std::string_view id);

    // Keep a plan another server told. False when something in it is out of its range, nothing is kept then
    // It writes only when this server has the plan with other limits or not at all
    bool learn(db::Database &database, const nlohmann::json &told);
} // namespace ansekai::auth::plan_store
