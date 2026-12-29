#include "ansekai/auth/plan_store.hpp"

#include "ansekai/game_mail/forms.hpp"

#include <algorithm>
#include <format>
#include <iostream>
#include <utility>

/**
 * Usings
 */
using ansekai::auth::Plan;
using ansekai::auth::plan_store::Outcome;
using ansekai::auth::plan_store::Refusal;
using ansekai::auth::plan_store::Use;
using ansekai::db::Database;
using ansekai::db::Transaction;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kLeastId = 2;
constexpr std::size_t kMostId = 24;
constexpr std::size_t kLeastName = 2;
constexpr std::size_t kMostName = 24;
constexpr std::size_t kMostNote = 80;
constexpr int64_t kLeastCents = 100;      // Only solo is free: a plan without a price would be one everybody can take
constexpr int64_t kMostCents = 1000000;

// Of whom a plan is, $1 is the plan and $2 the environment of Paddle that runs
#define ANSEKAI_PLAN_SUBSCRIPTIONS \
    "FROM billing_subscriptions s WHERE (s.plan = $1 OR (s.paid_plan = $1 AND s.paid_until > now())) AND s.status <> 'canceled' AND (s.environment = 'production' OR s.environment = $2)"
#define ANSEKAI_PLAN_GIFTS "FROM plan_gifts g WHERE g.plan = $1 AND g.ends_at > now()"
#define ANSEKAI_PLAN_REQUESTS "FROM plan_requests r WHERE r.plan = $1 AND r.status = 'pending'"

namespace
{
    bool valid_id(std::string_view id)
    {
        auto small = [](char sign) { return sign >= 'a' && sign <= 'z'; };

        return id.size() >= kLeastId && id.size() <= kMostId && small(id.front()) && id != ansekai::auth::kUnlimited &&
               std::ranges::all_of(id, [&small](char sign) { return small(sign) || (sign >= '0' && sign <= '9') || sign == '-'; });
    }

    // Words of a person on one line and without spaces around them, empty when they are too long or no text
    std::optional<std::string> clean_words(const std::string &text, std::size_t most)
    {
        auto line = ansekai::game_mail::clean_line(text, most);

        if (line)
        {
            line->erase(0, line->find_first_not_of(' '));
            line->erase(line->find_last_not_of(' ') + 1);
        }

        return line;
    }

    std::size_t letters_of(const std::string &text)
    {
        return static_cast<std::size_t>(std::ranges::count_if(text, [](char byte) { return (static_cast<unsigned char>(byte) & 0xC0) != 0x80; }));
    }

    Refusal refuse(int status, const char *error, json more = json::object())
    {
        return {status, error, std::move(more)};
    }

    // Changes of the plans come one after the other: how many there are, their names and which one is put forward are about all of them together
    void take_turn(Database &database)
    {
        ansekai::db::line_up(database, "plans");
    }

    // The row of a living plan, held for a change of it
    bool hold_for_change(Database &database, const std::string &id)
    {
        return !database.query("SELECT 1 FROM plans WHERE id = $1 AND deleted_at IS NULL FOR UPDATE", {id}).empty();
    }

    bool name_taken(Database &database, const std::string &name, const std::string &id)
    {
        return !database.query("SELECT 1 FROM plans WHERE lower(name) = lower($1) AND id <> $2 AND deleted_at IS NULL", {name, id}).empty();
    }

    // Put the words of a plan in order, what is wrong with them otherwise
    Outcome clean_plan_words(Plan &plan)
    {
        auto name = clean_words(plan.name, kMostName);
        auto english = clean_words(plan.note_en, kMostNote);
        auto turkish = clean_words(plan.note_tr, kMostNote);

        if (!name || letters_of(*name) < kLeastName)
        {
            return refuse(400, "invalid_name");
        }

        if (!english || !turkish)
        {
            return refuse(400, "invalid_note");
        }

        plan.name = std::move(*name);
        plan.note_en = std::move(*english);
        plan.note_tr = std::move(*turkish);

        return std::nullopt;
    }

    bool valid_cents(int64_t cents)
    {
        return cents >= kLeastCents && cents <= kMostCents;
    }

    // A plan made in code goes through the same check as one that was typed
    Outcome check_numbers(const Plan &plan)
    {
        if (!valid_cents(plan.cents))
        {
            return refuse(400, "invalid_cents");
        }

        Plan read;
        std::string wrong = ansekai::auth::check_limits(ansekai::auth::plan_json(plan)["limits"], ansekai::auth::budgets_json(plan), read);

        return wrong.empty() ? std::nullopt : Outcome(refuse(400, "invalid_limits", {{"field", wrong}}));
    }

    // Write a whole plan. One that is there takes only the price and the limits, its words and what the admin decided about it stay
    void write(Database &database, const Plan &plan)
    {
        auto or_null = [](const std::optional<int> &value) { return value ? ansekai::db::Value(std::to_string(*value)) : std::nullopt; };

        database.query("INSERT INTO plans AS p (id, name, note_en, note_tr, featured, price_cents, games, storage_bytes, loops, loop_ticks, loop_budget_ms, runs, file_bytes, "
                       "cache_memory_bytes, cache_disk_bytes, rooms, room_ticks, room_budget_ms, room_regions, included_cents, mail_accounts, mails_a_day, stopped_at) "
                       "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12, $13, $14, $15, $16, $17, $18, $19, $20, $21, $22, to_timestamp($23::bigint)) "
                       "ON CONFLICT (id) DO UPDATE SET price_cents = EXCLUDED.price_cents, games = EXCLUDED.games, storage_bytes = EXCLUDED.storage_bytes, loops = EXCLUDED.loops, "
                       "loop_ticks = EXCLUDED.loop_ticks, loop_budget_ms = EXCLUDED.loop_budget_ms, runs = EXCLUDED.runs, file_bytes = EXCLUDED.file_bytes, "
                       "cache_memory_bytes = EXCLUDED.cache_memory_bytes, cache_disk_bytes = EXCLUDED.cache_disk_bytes, rooms = EXCLUDED.rooms, room_ticks = EXCLUDED.room_ticks, "
                       "room_budget_ms = EXCLUDED.room_budget_ms, room_regions = EXCLUDED.room_regions, included_cents = EXCLUDED.included_cents, "
                       "mail_accounts = EXCLUDED.mail_accounts, mails_a_day = EXCLUDED.mails_a_day",
                       {plan.id, plan.name, plan.note_en, plan.note_tr, plan.featured ? "true" : "false", std::to_string(plan.cents), or_null(plan.game_limit), std::to_string(plan.storage_bytes),
                        std::to_string(plan.max_loops), std::to_string(plan.max_tick_rate), std::to_string(plan.loop_budget_ms), std::to_string(plan.included_runs),
                        std::to_string(plan.max_file_size), std::to_string(plan.cache_memory), std::to_string(plan.cache_disk), std::to_string(plan.max_rooms),
                        std::to_string(plan.max_room_tick_rate), std::to_string(plan.room_budget_ms), std::to_string(plan.max_room_regions), std::to_string(plan.included_cents),
                        or_null(plan.mail_accounts), std::to_string(plan.mail_day), plan.stopped ? ansekai::db::Value(std::to_string(*plan.stopped)) : std::nullopt});
    }

    // Keep a change and show it. Inside the transaction of a caller nothing is kept yet, and memory must not show what may be undone
    void finish(Database &database, Transaction &transaction)
    {
        transaction.commit();

        if (database.transaction_depth == 0)
        {
            ansekai::auth::load_plans(database);
        }
    }

    json defined(const Plan &plan)
    {
        json told = ansekai::auth::plan_json(plan);

        told["budgets"] = ansekai::auth::budgets_json(plan);

        return told;
    }

    // Did the plan ever have a price of Paddle, in any environment: only then a checkout with it can still stand open
    bool had_price(Database &database, const std::string &id)
    {
        return !database.query("SELECT 1 FROM site_settings s, jsonb_each(s.prices) e, "
                               "jsonb_array_elements(COALESCE(e.value -> 'sell', '[]') || COALESCE(e.value -> 'old', '[]')) p WHERE p ->> 'plan' = $1 LIMIT 1",
                               {id})
                    .empty();
    }
} // namespace

/**
 * Does anybody have the plan or will
 */
bool Use::any() const
{
    return accounts + subscriptions + gifts + requests > 0;
}

/**
 * Who has a plan as the admin reads it
 */
json Use::json() const
{
    return {{"accounts", accounts}, {"names", names}, {"subscriptions", subscriptions}, {"gifts", gifts}, {"requests", requests}};
}

/**
 * Who has a plan
 */
Use ansekai::auth::plan_store::use_of(Database &database, const std::string &id, std::string_view environment)
{
    const std::string runs(environment);
    Use use;

    use.accounts = std::stoll(*database.query("SELECT count(*) FROM users WHERE plan = $1", {id}).front()[0]);
    use.subscriptions = std::stoll(*database.query("SELECT count(*) " ANSEKAI_PLAN_SUBSCRIPTIONS, {id, runs}).front()[0]);
    use.gifts = std::stoll(*database.query("SELECT (SELECT count(*) " ANSEKAI_PLAN_GIFTS ") + (SELECT count(*) FROM jam_gifts WHERE plan = $1 AND done_at IS NULL AND cancelled_at IS NULL)", {id})
                                .front()[0]);
    use.requests = std::stoll(*database.query("SELECT count(*) " ANSEKAI_PLAN_REQUESTS, {id}).front()[0]);

    // The admin made by the setup has a name and maybe no email
    for (const auto &row : database.query("SELECT COALESCE(u.email, u.username, u.display_name) FROM users u WHERE u.plan = $1 OR u.id IN (SELECT s.user_id " ANSEKAI_PLAN_SUBSCRIPTIONS
                                          " UNION SELECT g.user_id " ANSEKAI_PLAN_GIFTS " UNION SELECT r.user_id " ANSEKAI_PLAN_REQUESTS ") ORDER BY u.plan = $1 DESC, u.created_at, u.id LIMIT 5",
                                          {id, runs}))
    {
        use.names.push_back(*row[0]);
    }

    return use;
}

/**
 * Did anybody ever have a plan
 */
bool ansekai::auth::plan_store::ever_used(Database &database, const std::string &id)
{
    return part_of_the_build(id) ||
           *database.query("SELECT EXISTS (SELECT 1 FROM plan_history WHERE plan = $1) OR EXISTS (SELECT 1 FROM plan_gifts WHERE plan = $1) OR "
                           "EXISTS (SELECT 1 FROM billing_subscriptions WHERE plan = $1 OR paid_plan = $1) OR EXISTS (SELECT 1 FROM jam_gifts WHERE plan = $1) OR "
                           "EXISTS (SELECT 1 FROM plan_requests WHERE plan = $1)",
                           {id})
                    .front()[0] == "t";
}

/**
 * Hold a plan that is given to somebody
 */
bool ansekai::auth::plan_store::hold(Database &database, const std::string &id)
{
    return !database.query("SELECT 1 FROM plans WHERE id = $1 AND deleted_at IS NULL FOR SHARE", {id}).empty();
}

/**
 * Make a plan
 */
Outcome ansekai::auth::plan_store::create(Database &database, const Plan &given)
{
    Plan plan = given;

    if (!valid_id(plan.id))
    {
        return refuse(400, "invalid_id");
    }

    if (auto wrong = clean_plan_words(plan))
    {
        return wrong;
    }

    if (auto wrong = check_numbers(plan))
    {
        return wrong;
    }

    Transaction transaction(database);

    take_turn(database);

    // Also the id of a deleted one: old bills would show the limits of the new plan
    if (!database.query("SELECT 1 FROM plans WHERE id = $1", {plan.id}).empty())
    {
        return refuse(409, "id_taken");
    }

    if (name_taken(database, plan.name, plan.id))
    {
        return refuse(409, "name_taken");
    }

    if (std::stoull(*database.query("SELECT count(*) FROM plans WHERE deleted_at IS NULL").front()[0]) >= kMostPlans)
    {
        return refuse(409, "too_many_plans", {{"most", kMostPlans}});
    }

    if (plan.featured)
    {
        database.query("UPDATE plans SET featured = false WHERE featured");
    }

    write(database, plan);
    finish(database, transaction);

    return std::nullopt;
}

/**
 * Change the words of a plan
 */
Outcome ansekai::auth::plan_store::change(Database &database, const std::string &id, const std::string &name, const std::string &note_en, const std::string &note_tr, bool featured)
{
    Plan words{.id = id, .name = name, .note_en = note_en, .note_tr = note_tr};
    Outcome wrong = clean_plan_words(words);
    Transaction transaction(database);

    take_turn(database);

    if (!hold_for_change(database, id))
    {
        return refuse(404, "plan_not_found");
    }

    if (wrong)
    {
        return wrong;
    }

    // The words of the site, the docs and the mails call the free plan by its name
    if (id == kSolo && words.name != *database.query("SELECT name FROM plans WHERE id = $1", {id}).front()[0])
    {
        return refuse(400, "invalid_name");
    }

    if (name_taken(database, words.name, id))
    {
        return refuse(409, "name_taken");
    }

    if (featured)
    {
        database.query("UPDATE plans SET featured = false WHERE featured AND id <> $1", {id});
    }

    database.query("UPDATE plans SET name = $2, note_en = $3, note_tr = $4, featured = $5 WHERE id = $1", {id, words.name, words.note_en, words.note_tr, featured ? "true" : "false"});
    finish(database, transaction);

    return std::nullopt;
}

/**
 * Change the limits and the price of a plan nobody had
 */
Outcome ansekai::auth::plan_store::change_limits(Database &database, const Plan &plan)
{
    Transaction transaction(database);

    take_turn(database);

    if (!hold_for_change(database, plan.id))
    {
        return refuse(404, "plan_not_found");
    }

    // Held: whoever gives the plan at this moment did so before, or gets it with the new limits
    if (ever_used(database, plan.id))
    {
        return refuse(409, "plan_used");
    }

    if (auto wrong = check_numbers(plan))
    {
        return wrong;
    }

    // The database checks the whole row, also the part of it that stays
    Plan whole = plan;

    whole.name = *database.query("SELECT name FROM plans WHERE id = $1", {plan.id}).front()[0];
    write(database, whole);
    finish(database, transaction);

    return std::nullopt;
}

/**
 * Stop selling a plan
 */
Outcome ansekai::auth::plan_store::stop(Database &database, const std::string &id)
{
    if (id == kSolo)
    {
        return refuse(400, "invalid_id");
    }

    Transaction transaction(database);

    take_turn(database);

    // One that is stopped keeps the time of its last sale
    if (database.query("UPDATE plans SET stopped_at = COALESCE(stopped_at, now()) WHERE id = $1 AND deleted_at IS NULL RETURNING 1", {id}).empty())
    {
        return refuse(404, "plan_not_found");
    }

    finish(database, transaction);

    return std::nullopt;
}

/**
 * Sell a plan again
 */
Outcome ansekai::auth::plan_store::sell(Database &database, const std::string &id)
{
    // It is always there, so nobody has to sell it
    if (id == kSolo)
    {
        return refuse(400, "invalid_id");
    }

    Transaction transaction(database);

    take_turn(database);

    if (database.query("UPDATE plans SET stopped_at = NULL WHERE id = $1 AND deleted_at IS NULL RETURNING 1", {id}).empty())
    {
        return refuse(404, "plan_not_found");
    }

    finish(database, transaction);

    return std::nullopt;
}

/**
 * Take a plan away
 */
Outcome ansekai::auth::plan_store::remove(Database &database, const std::string &id, std::string_view environment)
{
    if (id == kSolo)
    {
        return refuse(400, "invalid_id");
    }

    Transaction transaction(database);

    take_turn(database);

    // Whoever gives the plan holds it for reading: what they gave is there once this statement comes back, and nobody gives it from here on
    if (!hold_for_change(database, id))
    {
        return refuse(404, "plan_not_found");
    }

    auto sale = database.query(std::format("SELECT stopped_at IS NOT NULL, stopped_at + interval '{0} hours' > now(), "
                                           "to_char((stopped_at + interval '{0} hours') AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM plans WHERE id = $1",
                                           kCheckoutFor.count()),
                               {id})
                    .front();

    if (*sale[0] != "t")
    {
        return refuse(409, "plan_sold_lately", {{"until", nullptr}});
    }

    if (Use use = use_of(database, id, environment); use.any())
    {
        return refuse(409, "plan_in_use", use.json());
    }

    // Somebody may stand in the checkout with it. Paddle takes the money whatever this server says, and the account would pay each month for a plan no page shows
    if (*sale[1] == "t" && had_price(database, id))
    {
        return refuse(409, "plan_sold_lately", {{"until", *sale[2]}});
    }

    database.query("UPDATE plans SET deleted_at = now(), featured = false WHERE id = $1", {id});
    finish(database, transaction);

    return std::nullopt;
}

/**
 * A plan for another server
 */
std::optional<json> ansekai::auth::plan_store::definition(std::string_view id)
{
    auto plan = part_of_the_build(id) ? std::nullopt : plan_row(id);

    return plan ? std::optional(defined(*plan)) : std::nullopt;
}

/**
 * Keep a plan another server told
 */
bool ansekai::auth::plan_store::learn(Database &database, const json &told)
{
    auto text = [&told](const char *name) { return told.is_object() && told.contains(name) && told[name].is_string() ? told[name].get<std::string>() : std::string(); };
    auto cents = told.is_object() ? told.find("cents") : told.end();
    Plan plan;

    plan.id = text("id");
    plan.name = text("name");

    if (!valid_id(plan.id) || clean_plan_words(plan) || cents == told.end() || !cents->is_number_integer())
    {
        return false;
    }

    // The plans of the build are the same on every server, nobody has to tell them
    if (part_of_the_build(plan.id))
    {
        return true;
    }

    plan.cents = cents->get<int64_t>();

    std::string wrong = valid_cents(plan.cents) ? check_limits(told.value("limits", json()), told.value("budgets", json()), plan) : "cents";

    if (!wrong.empty())
    {
        std::cerr << "the plan " << plan.id << " another server told is left out, this build can't hold its " << wrong << std::endl;
        return false;
    }

    // An account comes again and again with the same plan
    auto known = plan_row(plan.id);

    if (known && known->cents == plan.cents && plan_json(*known)["limits"] == plan_json(plan)["limits"] && budgets_json(*known) == budgets_json(plan))
    {
        return true;
    }

    write(database, plan);
    load_plans(database);

    return true;
}
