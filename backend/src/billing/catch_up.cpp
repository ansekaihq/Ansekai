#include "ansekai/billing/catch_up.hpp"

#include "ansekai/billing/billing.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/office/papers.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <format>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>

/**
 * Usings
 */
using ansekai::billing::catch_up::Found;
using ansekai::billing::catch_up::Kept;
using ansekai::billing::catch_up::Paid;
using ansekai::billing::catch_up::Written;
using ansekai::db::Database;
using json = nlohmann::json;
namespace paddle = ansekai::billing::paddle;

/**
 * Constants
 */
constexpr std::array<std::string_view, 12> kMonthNames = {"January", "February", "March", "April", "May", "June",
                                                          "July", "August", "September", "October", "November", "December"};
constexpr int kMostPages = 2000;       // A list that never ends is no list of Paddle
constexpr int64_t kDelivery = 4 * 24 * 60 * 60; // Seconds. Paddle tries for three days to tell something: what happened long before the copy may have been heard after it
constexpr std::size_t kMostLines = 200; // On the page, of each kind there may be thousands

namespace
{
    std::atomic<bool> charges_held = false;
    std::atomic<bool> buyers_wait = false;

    std::string text(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return object.is_object() && field != object.end() && field->is_string() ? field->get<std::string>() : "";
    }

    json part(const json &object, const char *name)
    {
        return object.is_object() && object.contains(name) ? object[name] : json(nullptr);
    }

    // Paddle writes amounts as text, and what this server gave along comes back as it was
    std::optional<int64_t> number_in(const json &object, const char *name)
    {
        std::string digits = text(object, name);
        int64_t value = 0;
        auto end = digits.data() + digits.size();

        return !digits.empty() && std::from_chars(digits.data(), end, value).ptr == end ? std::optional(value) : std::nullopt;
    }

    bool is_month(const std::string &month)
    {
        return month.size() == 7 && month[4] == '-' && std::ranges::all_of(month.substr(0, 4) + month.substr(5), [](char letter) { return letter >= '0' && letter <= '9'; }) &&
               month.substr(5) >= "01" && month.substr(5) <= "12";
    }

    void add_line(Found &found, json line)
    {
        if (found.lines.size() < kMostLines)
        {
            found.lines.push_back(std::move(line));
        }
    }

    std::string moment(int64_t seconds)
    {
        return std::format("{:%Y-%m-%dT%H:%M:%SZ}", std::chrono::sys_seconds(std::chrono::seconds(seconds)));
    }

    // Go through a list of Paddle from its first page to its last one. Gives why it couldn't, empty when all of it was seen
    std::string through(const std::string &path, const std::function<void(const json &)> &look)
    {
        std::string after;

        for (int page = 0; page < kMostPages; page++)
        {
            auto answer = paddle::call("GET", path + (after.empty() ? "" : "&after=" + after));

            if (answer.status != 200 || !answer.body.is_array())
            {
                return paddle::problem(answer);
            }

            std::string last;

            for (const json &item : answer.body)
            {
                look(item);
                last = text(item, "event_id").empty() ? text(item, "id") : text(item, "event_id");
            }

            if (!answer.more)
            {
                return "";
            }

            // The same page again would go on for good
            if (last.empty() || last == after)
            {
                return "Paddle gives the same page again and again";
            }

            after = last;
        }

        return "Paddle has more pages than anybody could read";
    }

    // Whose customer it is, from what Paddle tells of a subscription or a payment. One this server lost comes back from what it gave Paddle when it made the customer
    // or the checkout, and its account with it: without a password, whoever has the inbox makes a new one. A customer of before the copy that isn't in it had an
    // account here that was closed, and stays closed
    std::string account_of(Database &database, const json &data, int64_t since, std::set<std::string> &strangers, Found &found)
    {
        std::string customer = text(data, "customer_id");
        auto known = database.query("SELECT user_id FROM billing_customers WHERE customer_id = $1", {customer});

        if (!known.empty() || customer.empty() || strangers.contains(customer))
        {
            return known.empty() ? "" : *known.front()[0];
        }

        auto answer = paddle::call("GET", "/customers/" + customer);

        // Paddle has too much to do or is away. What it can't tell now may be an account, so nothing is decided about it
        if (answer.status != 200 && answer.status != 404)
        {
            throw std::runtime_error(paddle::problem(answer));
        }

        const json carried = part(data, "custom_data");
        std::string user = text(part(answer.body, "custom_data"), "user_id");
        std::string email = text(answer.body, "email");

        // Paddle knew this customer from before its account came here, then only the checkout says whose it is
        if (user.empty() && ansekai::billing::from_checkout(text(carried, "user_id"), customer, text(carried, "proof")))
        {
            user = text(carried, "user_id");
        }

        std::string made_at = text(answer.body, "created_at");
        bool closed = !text(part(answer.body, "custom_data"), "user_id").empty() && !made_at.empty() && made_at < moment(since);

        if (closed || !ansekai::core::is_uuid(user) || email.find('@') == std::string::npos)
        {
            strangers.insert(customer);

            return "";
        }

        if (!database.query("INSERT INTO users (id, email, display_name) SELECT $1, $2, $3 WHERE NOT EXISTS (SELECT 1 FROM users WHERE id = $1 OR lower(email) = lower($2)) "
                            "ON CONFLICT DO NOTHING RETURNING id",
                            {user, email, text(answer.body, "name")})
                 .empty())
        {
            add_line(found, {{"kind", "account"}, {"id", user}, {"email", email}});
        }

        // Somebody who wasn't known here any more may have signed up again before Paddle was asked. Both accounts proved the same inbox, so what was bought is theirs
        auto taken = database.query("INSERT INTO billing_customers (user_id, customer_id, environment) SELECT id, $2, $3 FROM users WHERE id = $1 "
                                    "OR (lower(email) = lower($4) AND NOT EXISTS (SELECT 1 FROM users WHERE id = $1)) ON CONFLICT DO NOTHING RETURNING user_id",
                                    {user, customer, paddle::environment(), email});

        if (taken.empty())
        {
            strangers.insert(customer);
        }

        return taken.empty() ? "" : *taken.front()[0];
    }

    std::vector<Kept> charges_of(Database &database, const std::string &user, const std::string &environment)
    {
        std::vector<Kept> charges;

        for (const auto &row : database.query("SELECT id, subscription_id, transaction_id, status, cents, office FROM overage_charges WHERE user_id = $1 AND environment = $2 ORDER BY id",
                                              {user, environment}))
        {
            charges.push_back({std::stoll(*row[0]), *row[1], *row[2], *row[3], std::stoll(*row[4]), std::stoll(*row[5])});
        }

        return charges;
    }

    std::string email_of(Database &database, const std::string &user)
    {
        auto rows = database.query("SELECT COALESCE(NULLIF(email, ''), username, '') FROM users WHERE id = $1", {user});

        return rows.empty() ? "" : *rows.front()[0];
    }

    // Write one payment down as the charge it was. True when only a person can say what it is
    bool keep_paid(Database &database, const Paid &paid, int64_t since, std::set<std::string> &strangers, Found &found)
    {
        if (!database.query("SELECT 1 FROM overage_charges WHERE transaction_id = $1", {paid.transaction}).empty())
        {
            return false;
        }

        auto owner = database.query("SELECT user_id FROM billing_subscriptions WHERE id = $1", {paid.subscription});
        std::string user = owner.empty() ? account_of(database, {{"customer_id", paid.customer}}, since, strangers, found) : *owner.front()[0];

        // Nobody here can be charged for it a second time
        if (user.empty())
        {
            add_line(found, {{"kind", "nobody"}, {"id", paid.transaction}, {"cents", paid.cents}});

            return false;
        }

        auto written = ansekai::billing::catch_up::write_down(database, user, paid);

        if (written == Written::Unclear)
        {
            add_line(found, {{"kind", "unread"}, {"id", paid.transaction}, {"cents", paid.cents}, {"email", email_of(database, user)}});

            return true;
        }

        ansekai::billing::refresh_limits(database, user);

        if (written == Written::New)
        {
            add_line(found, {{"kind", "charge"}, {"id", paid.transaction}, {"cents", paid.cents}, {"email", email_of(database, user)}});
        }

        return false;
    }
} // namespace

/**
 * What a line says
 */
std::string ansekai::billing::catch_up::words_of(const std::string &plan, const std::string &month)
{
    return "Use above the " + plan + " plan in " + std::string(kMonthNames[std::stoi(month.substr(5, 2)) - 1]) + " " + month.substr(0, 4);
}

json ansekai::billing::catch_up::mark_of(int64_t charge, int64_t office, const std::string &month)
{
    return {{"charge", std::to_string(charge)}, {"office", std::to_string(office)}, {"month", month}};
}

std::string ansekai::billing::catch_up::month_in(std::string_view words)
{
    // The last two words, a plan may have the name of a month
    std::size_t space = words.rfind(' ');
    std::string_view year = space == std::string_view::npos ? std::string_view() : words.substr(space + 1);
    std::string_view before = words.substr(0, space == std::string_view::npos ? 0 : space);
    std::string_view name = before.substr(before.rfind(' ') + 1);
    auto found = std::ranges::find(kMonthNames, name);
    std::string month = found == kMonthNames.end() ? "" : std::format("{}-{:02}", year, found - kMonthNames.begin() + 1);

    return is_month(month) ? month : "";
}

/**
 * Read a charge of Paddle
 */
std::optional<Paid> ansekai::billing::catch_up::paid_of(const json &transaction)
{
    std::string status = text(transaction, "status");

    // One that Paddle still collects counts as paid: it isn't asked for a second time meanwhile
    if (text(transaction, "origin") != "subscription_charge" || text(transaction, "id").empty() || status == "canceled" || status == "draft" || status == "ready")
    {
        return std::nullopt;
    }

    Paid paid{text(transaction, "id"), text(transaction, "subscription_id"), text(transaction, "customer_id"), text(transaction, "created_at"), 0, {}, std::nullopt, 1};
    const json items = part(transaction, "items");
    bool all_read = items.is_array() && !items.empty();

    for (const json &item : items.is_array() ? items : json::array())
    {
        const json price = part(item, "price");
        const json mark = part(price, "custom_data");
        auto amount = number_in(part(price, "unit_price"), "amount");
        std::string month = is_month(text(mark, "month")) ? text(mark, "month") : month_in(text(price, "description"));
        int64_t quantity = item.contains("quantity") && item["quantity"].is_number_integer() ? item["quantity"].get<int64_t>() : 1;

        if (!amount || month.empty())
        {
            all_read = false;
            continue;
        }

        paid.cents += *amount * quantity;
        paid.months[month] += *amount * quantity;
        paid.charge = paid.charge ? paid.charge : number_in(mark, "charge");
        paid.office = number_in(mark, "office").value_or(paid.office);
    }

    if (!all_read)
    {
        paid.months.clear();
        paid.cents = number_in(part(part(transaction, "details"), "totals"), "subtotal").value_or(0);
    }

    return paid;
}

/**
 * Which charge is it
 */
std::optional<int64_t> ansekai::billing::catch_up::same_charge(const std::vector<Kept> &charges, const Paid &paid)
{
    std::optional<int64_t> alike;

    for (const Kept &charge : charges)
    {
        bool open = charge.transaction.empty() && charge.cents == paid.cents;

        // The one it names. Numbers begin again after an older database was put back by hand, so the amount has to fit too
        if (paid.charge && *paid.charge == charge.id && open)
        {
            return charge.id;
        }

        // One of before it named any. It was sent on this subscription, or was still waiting when the copy was made
        if (!paid.charge && open && !alike && (charge.subscription == paid.subscription || charge.subscription.empty()))
        {
            alike = charge.id;
        }
    }

    return alike;
}

/**
 * Write a payment down
 */
Written ansekai::billing::catch_up::write_down(Database &database, const std::string &user, const Paid &paid)
{
    std::string environment = paddle::environment();
    auto same = same_charge(charges_of(database, user, environment), paid);

    if (same)
    {
        database.query("UPDATE overage_charges SET status = 'charged', transaction_id = $2, subscription_id = $3, detail = '', updated_at = now() WHERE id = $1",
                       {std::to_string(*same), paid.transaction, paid.subscription});
    }
    else if (paid.months.empty())
    {
        return Written::Unclear;
    }
    else
    {
        database.query("INSERT INTO overage_charges (user_id, environment, months, cents, reason, status, transaction_id, subscription_id, detail, created_at, office) "
                       "VALUES ($1, $2, $3::jsonb, $4, 'week', 'charged', $5, $6, '', $7::timestamptz, $8)",
                       {user, environment, json(paid.months).dump(), std::to_string(paid.cents), paid.transaction, paid.subscription, paid.created_at, std::to_string(paid.office)});
    }

    ansekai::billing::count_refunds(database, paid.transaction);

    return same ? Written::Known : Written::New;
}

/**
 * Do charges wait
 */
bool ansekai::billing::catch_up::held()
{
    return charges_held;
}

bool ansekai::billing::catch_up::buying_rests()
{
    return buyers_wait;
}

void ansekai::billing::catch_up::read(Database &database)
{
    charges_held = *database.query("SELECT charges_held FROM office.here").front()[0] == "t";
    buyers_wait = !database.query("SELECT 1 FROM office.parts WHERE part = 'events' AND state = 'waiting'").empty();
}

/**
 * The events since the copy
 */
Found ansekai::billing::catch_up::events(Database &database, int64_t since)
{
    Found found;
    std::set<std::string> strangers; // Customers nobody here has, asked for once
    std::string from = moment(since - kDelivery); // Each counts once by its id, so what was heard before the copy changes nothing
    int taken = 0;
    int failed = 0;

    found.problem = through("/events?per_page=200&order_by=id[ASC]&from=" + from, [&](const json &event)
    {
        std::string type = text(event, "event_type");
        const json data = part(event, "data");
        bool wanted = type.starts_with("subscription.") || type == "transaction.completed" || type.starts_with("adjustment.");

        if (!wanted || !data.is_object() || text(event, "occurred_at") < from || !database.query("SELECT 1 FROM billing_events WHERE id = $1", {text(event, "event_id")}).empty())
        {
            return;
        }

        // It isn't written down as taken either: when the account comes back later, the next look finds the event again
        if (account_of(database, data, since, strangers, found).empty())
        {
            if (!text(data, "customer_id").empty())
            {
                add_line(found, {{"kind", "nobody"}, {"id", text(data, "id")}, {"what", type}});
            }

            return;
        }

        // One that can't be taken leaves the others their turn, a person looks at it. While the database is away nobody goes on
        try
        {
            ansekai::billing::take_event(database, event, true);
            taken++;
        }
        catch (const ansekai::db::DatabaseError &error)
        {
            if (error.passes())
            {
                throw;
            }

            std::cerr << "the event " << text(event, "event_id") << " of Paddle couldn't be taken: " << error.what() << std::endl;
            add_line(found, {{"kind", "failed"}, {"id", text(event, "event_id")}, {"what", type}});
            failed++;
        }
    });

    found.done = found.problem.empty();
    found.unclear = failed > 0;
    found.lines.insert(found.lines.begin(), json({{"kind", "events"}, {"count", taken}})); // Without json() it would be two entries

    return found;
}

/**
 * The charges since the copy
 */
Found ansekai::billing::catch_up::charges(Database &database, int64_t since)
{
    Found found;
    std::set<std::string> strangers;

    found.problem = through("/transactions?per_page=30&order_by=id[ASC]&origin=subscription_charge&created_at[GTE]=" + moment(since), [&](const json &transaction)
    {
        if (auto paid = paid_of(transaction))
        {
            found.unclear = keep_paid(database, *paid, since, strangers, found) || found.unclear;
        }
    });

    // What the server before this one sent and never heard of: Paddle has nothing of it now, and a machine that was only frozen could still send it
    for (const auto &row : database.query("SELECT c.id, c.cents, COALESCE(NULLIF(u.email, ''), u.username, '') FROM overage_charges c JOIN users u ON u.id = c.user_id "
                                          "WHERE c.status = 'unsure' AND c.environment = $1 AND c.office <> $2 ORDER BY c.id",
                                          {paddle::environment(), std::to_string(ansekai::office::number(database))}))
    {
        add_line(found, {{"kind", "left"}, {"id", *row[0]}, {"cents", std::stoll(*row[1])}, {"email", *row[2]}});
    }

    found.done = found.problem.empty();

    return found;
}

/**
 * Charges go out again
 */
void ansekai::billing::catch_up::let_go(Database &database)
{
    database.query("UPDATE office.here SET charges_held = false");
    read(database);
}

bool ansekai::billing::catch_up::send_again(Database &database, int64_t charge)
{
    // As failed: the round sends it like any other, once the members say that this server is the main
    return !database.query("UPDATE overage_charges SET office = $2, status = 'failed', detail = '', updated_at = now() - interval '1 day' WHERE id = $1 AND status = 'unsure' AND office <> $2 RETURNING id",
                           {std::to_string(charge), std::to_string(ansekai::office::number(database))})
                .empty();
}
