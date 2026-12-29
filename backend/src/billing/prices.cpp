#include "ansekai/billing/prices.hpp"

#include "ansekai/auth/plan_store.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/billing/paddle.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/site/site.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <iterator>
#include <utility>

/**
 * Usings
 */
using ansekai::billing::prices::Book;
using ansekai::billing::prices::Listed;
using ansekai::billing::prices::Price;
using ansekai::billing::prices::Trial;
using ansekai::db::Database;
using ansekai::db::Transaction;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kCodePrefix = "pri_";
constexpr std::size_t kMostCode = 64;   // One of Paddle has 30 letters
constexpr std::size_t kMostAmount = 15; // Digits of an amount, more is no price anybody pays

namespace
{
    std::string text(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<int64_t> number(const json &object, const char *name)
    {
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
    }

    const json &part(const json &object, const char *name)
    {
        static const json none;
        auto field = object.is_object() ? object.find(name) : object.end();

        return field != object.end() ? *field : none;
    }

    std::optional<Trial> trial_from(const json &trial)
    {
        int64_t frequency = number(trial, "frequency").value_or(0);

        return frequency > 0 && frequency < 10000 ? std::optional(Trial{text(trial, "interval"), static_cast<int>(frequency)}) : std::nullopt;
    }

    // An entry that isn't a price is left
    std::vector<Price> prices_from(const json &list)
    {
        std::vector<Price> prices;

        for (const auto &item : list.is_array() ? list : json::array())
        {
            Price price{.plan = text(item, "plan"),
                        .interval = text(item, "interval"),
                        .id = text(item, "id"),
                        .again = text(item, "again"),
                        .cents = number(item, "cents"),
                        .currency = text(item, "currency"),
                        .trial = trial_from(part(item, "trial")),
                        .replaced_at = number(item, "replacedAt").value_or(0)};

            if (!price.plan.empty() && !price.interval.empty() && price.id.starts_with(kCodePrefix))
            {
                prices.push_back(std::move(price));
            }
        }

        return prices;
    }

    json prices_json(const std::vector<Price> &prices)
    {
        json list = json::array();

        for (const auto &price : prices)
        {
            json item = {{"plan", price.plan}, {"interval", price.interval}, {"id", price.id}, {"again", price.again}};

            if (price.cents)
            {
                item["cents"] = *price.cents;
                item["currency"] = price.currency;
                item["trial"] = ansekai::billing::prices::trial_json(price.trial);
            }

            if (price.replaced_at != 0)
            {
                item["replacedAt"] = price.replaced_at;
            }

            list.push_back(std::move(item));
        }

        return list;
    }

    // Was the plan sold within the last day, whoever stood in its checkout may still end it
    bool sold_lately(const ansekai::auth::Plan &plan, int64_t now)
    {
        constexpr int64_t kSeconds = std::chrono::duration_cast<std::chrono::seconds>(ansekai::auth::plan_store::kCheckoutFor).count();

        return !plan.deleted && (!plan.stopped || now - *plan.stopped < kSeconds);
    }

    // The parts of an entry of the list of the env file
    std::vector<std::string> split(const std::string &text, char by)
    {
        std::vector<std::string> parts;
        std::size_t start = 0;

        while (true)
        {
            std::size_t end = text.find(by, start);
            std::string one = text.substr(start, end == std::string::npos ? std::string::npos : end - start);

            one.erase(0, one.find_first_not_of(" \t\r\n"));
            one.erase(one.find_last_not_of(" \t\r\n") + 1);
            parts.push_back(std::move(one));

            if (end == std::string::npos)
            {
                return parts;
            }

            start = end + 1;
        }
    }

    // Read the settings with their row held, change the book of an environment and keep it. True when `change` changed something
    template <typename Work> bool change_book(Database &database, const std::string &environment, Work &&change)
    {
        {
            Transaction transaction(database);
            auto rows = database.query("SELECT prices::text FROM site_settings FOR UPDATE");

            if (rows.empty())
            {
                return false;
            }

            json stored = ansekai::core::stored_json(*rows.front()[0]);
            Book book = ansekai::billing::prices::book_from(stored, environment);

            if (!change(book))
            {
                return false;
            }

            ansekai::billing::prices::put_book(stored, environment, book);
            database.query("UPDATE site_settings SET prices = $1::jsonb", {stored.dump()});
            transaction.commit();
        }

        ansekai::site::load(database);

        return true;
    }
} // namespace

/**
 * Is this the code of the price or of the same one without its trial
 */
bool Price::is(std::string_view code) const
{
    return !code.empty() && (id == code || again == code);
}

/**
 * Read the book of an environment
 */
Book ansekai::billing::prices::book_from(const json &prices, const std::string &environment)
{
    const json &stored = part(prices, environment.c_str());
    const json &imported = part(stored, "imported");

    return {prices_from(part(stored, "sell")), prices_from(part(stored, "old")), imported.is_boolean() && imported.get<bool>()};
}

/**
 * Write the book of an environment
 */
void ansekai::billing::prices::put_book(json &prices, const std::string &environment, const Book &book)
{
    if (!prices.is_object())
    {
        prices = json::object();
    }

    prices[environment] = {{"sell", prices_json(book.sell)}, {"old", prices_json(book.old)}, {"imported", book.imported}};
}

Book ansekai::billing::prices::book_of(const std::string &environment)
{
    return book_from(ansekai::core::parse_json(ansekai::site::settings()->prices), environment);
}

/**
 * Is this a code of Paddle
 */
bool ansekai::billing::prices::valid_code(std::string_view code)
{
    auto fine = [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= 'A' && sign <= 'Z') || (sign >= '0' && sign <= '9') || sign == '_'; };

    return code.starts_with(kCodePrefix) && code.size() > kCodePrefix.size() && code.size() <= kMostCode && std::ranges::all_of(code, fine);
}

/**
 * Read a price of Paddle
 */
Listed ansekai::billing::prices::listed(const json &price)
{
    const json &unit = part(price, "unit_price");
    const json &cycle = part(price, "billing_cycle");
    std::string product = text(part(price, "product"), "name");
    std::string own = text(price, "description");
    std::string amount = text(unit, "amount");
    bool readable = !amount.empty() && amount.size() <= kMostAmount && std::ranges::all_of(amount, [](char digit) { return digit >= '0' && digit <= '9'; });

    return {.id = text(price, "id"),
            .name = product == own ? own : product.empty() || own.empty() ? product + own : product + " · " + own,
            .cents = readable ? std::stoll(amount) : 0,
            .currency = text(unit, "currency_code"),
            .interval = text(cycle, "interval"),
            .frequency = static_cast<int>(std::clamp<int64_t>(number(cycle, "frequency").value_or(0), 0, 10000)),
            .trial = trial_from(part(price, "trial_period")),
            .active = text(price, "status") == "active"};
}

json ansekai::billing::prices::trial_json(const std::optional<Trial> &trial)
{
    return trial ? json{{"interval", trial->interval}, {"frequency", trial->frequency}} : json(nullptr);
}

/**
 * Do the payments of an environment run
 */
bool ansekai::billing::prices::runs(const std::string &environment)
{
    if (!paddle::has_keys(environment))
    {
        return false;
    }

    Book book = book_of(environment);

    return !book.sell.empty() || !book.old.empty();
}

/**
 * Does an environment sell something
 */
bool ansekai::billing::prices::sells(const std::string &environment)
{
    return paddle::has_keys(environment) && !sold(environment).empty();
}

/**
 * The prices of plans that are sold
 */
std::vector<Price> ansekai::billing::prices::sold(const std::string &environment)
{
    auto prices = book_of(environment).sell;

    std::erase_if(prices, [](const Price &price) { return !ansekai::auth::sellable_plan(price.plan); });

    return prices;
}

/**
 * The price of a plan for an interval
 */
const Price *ansekai::billing::prices::price_for(const Book &book, std::string_view plan, std::string_view interval)
{
    auto found = std::ranges::find_if(book.sell, [&](const Price &price) { return price.plan == plan && price.interval == interval; });

    return found == book.sell.end() ? nullptr : &*found;
}

/**
 * The price with a code
 */
const Price *ansekai::billing::prices::price_with(const Book &book, std::string_view code)
{
    for (const auto *list : {&book.sell, &book.old})
    {
        if (auto found = std::ranges::find_if(*list, [&code](const Price &price) { return price.is(code); }); found != list->end())
        {
            return &*found;
        }
    }

    return nullptr;
}

/**
 * Can a subscription begin with a price
 */
bool ansekai::billing::prices::still_sold(const Book &book, const Price &price, int64_t now)
{
    constexpr int64_t kSeconds = std::chrono::duration_cast<std::chrono::seconds>(ansekai::auth::plan_store::kCheckoutFor).count();
    auto plan = ansekai::auth::plan_row(price.plan);

    if (!plan || !sold_lately(*plan, now))
    {
        return false;
    }

    return std::ranges::contains(book.sell, price.id, &Price::id) || now - price.replaced_at < kSeconds;
}

/**
 * Who has a code already
 */
const Price *ansekai::billing::prices::owner_of(const Book &book, std::string_view code, std::string_view plan, std::string_view interval)
{
    for (const auto *list : {&book.sell, &book.old})
    {
        for (const Price &price : *list)
        {
            if (price.is(code) && (price.plan != plan || price.interval != interval))
            {
                return &price;
            }
        }
    }

    return nullptr;
}

/**
 * Sell a plan for another price
 */
void ansekai::billing::prices::replace(Book &book, const std::string &plan, const std::string &interval, const std::optional<Price> &next, int64_t now)
{
    auto same = [](const Price &one, const Price &other) { return one.id == other.id && one.again == other.again; };

    if (const Price *before = price_for(book, plan, interval))
    {
        Price gone = *before;

        gone.replaced_at = now;
        std::erase_if(book.old, [&](const Price &price) { return same(price, gone); });
        book.old.insert(book.old.begin(), std::move(gone));
        std::erase_if(book.sell, [&](const Price &price) { return price.plan == plan && price.interval == interval; });
    }

    if (next)
    {
        std::erase_if(book.old, [&](const Price &price) { return same(price, *next); });
        book.sell.push_back(*next);
        book.sell.back().replaced_at = 0;
    }

    // The admin decided, a list that is still in the env file has nothing to say here from now on
    book.imported = true;
}

/**
 * The newest price of a plan whose amount is known
 */
const Price *ansekai::billing::prices::last_known(const Book &book, std::string_view plan, std::string_view interval)
{
    for (const auto *list : {&book.sell, &book.old})
    {
        for (const Price &price : *list)
        {
            if (price.plan == plan && price.interval == interval && price.cents)
            {
                return &price;
            }
        }
    }

    return nullptr;
}

/**
 * Prices as the site shows them
 */
json ansekai::billing::prices::offers(const std::vector<Price> &prices)
{
    json offers = json::object();

    for (const auto &price : prices)
    {
        if (price.cents)
        {
            offers[price.plan][price.interval] = {{"cents", *price.cents}, {"currency", price.currency}, {"trial", trial_json(price.trial)}};
        }
    }

    return offers;
}

/**
 * Read a list of the env file
 */
std::vector<Price> ansekai::billing::prices::read_list(const std::string &list, const Book &book, std::vector<std::string> &left_out)
{
    Book known = book;

    known.sell.clear();

    for (const std::string &entry : split(list, ','))
    {
        auto parts = split(entry, ':');

        // A comma at the end or two in a row are no mistake worth a line
        if (entry.empty())
        {
            continue;
        }

        parts.resize(std::max<std::size_t>(parts.size(), 4));

        Price price{.plan = parts[0], .interval = parts[1], .id = parts[2], .again = parts[3]};
        auto plan = ansekai::auth::plan_row(price.plan);
        const char *problem = parts.size() > 4                                                                  ? "it has more than four parts"
                              : !plan || plan->deleted || plan->cents == 0                                      ? "there is no such plan with a price"
                              : price.interval != "month" && price.interval != "year"                           ? "a price is for a month or a year"
                              : !valid_code(price.id) || (!price.again.empty() && !valid_code(price.again))     ? "a price of Paddle begins with pri_"
                              : price.id == price.again                                                         ? "the price without the trial is another one"
                              : price_for(known, price.plan, price.interval) != nullptr                         ? "the plan has a price for it already"
                              : owner_of(known, price.id, price.plan, price.interval) != nullptr ||
                                      owner_of(known, price.again, price.plan, price.interval) != nullptr       ? "the price belongs to another plan or interval"
                                                                                                                : nullptr;

        if (problem != nullptr)
        {
            left_out.push_back(entry + ": " + problem);
            continue;
        }

        known.sell.push_back(std::move(price));
    }

    return known.sell;
}

/**
 * Take the list of the env file into the database
 */
void ansekai::billing::prices::take_over(Database &database, const std::string &environment, const std::string &list)
{
    // The accounts and what they pay are on the main, a node sells nothing
    if (ansekai::site::settings()->role != "main")
    {
        return;
    }

    std::size_t taken = 0;
    std::vector<std::string> left_out;
    bool done = false;

    bool changed = change_book(database, environment,
                               [&](Book &book)
                               {
                                   done = book.imported;

                                   if (book.imported || (list.empty() && book.sell.empty()))
                                   {
                                       return false;
                                   }

                                   // The admin of a release before this one picked its prices already, those stay
                                   if (book.sell.empty())
                                   {
                                       book.sell = read_list(list, book, left_out);
                                       taken = book.sell.size();
                                       std::erase_if(book.old, [&](const Price &price)
                                                     { return std::ranges::any_of(book.sell, [&](const Price &other) { return other.id == price.id && other.again == price.again; }); });
                                   }

                                   book.imported = true;

                                   return true;
                               });

    for (const std::string &entry : left_out)
    {
        std::cerr << "a price of the " << environment << " of Paddle in the env file was left out, " << entry << std::endl;
    }

    if (changed && taken > 0)
    {
        std::cerr << taken << " prices of the " << environment << " of Paddle went from the env file into the database" << std::endl;
    }

    if ((changed || done) && !list.empty())
    {
        std::cerr << "the prices of the " << environment << " of Paddle in the env file do nothing any more, the line can go: they are on the page Plans of the admin side" << std::endl;
    }
}

/**
 * Keep what Paddle takes for prices
 */
void ansekai::billing::prices::learn(Database &database, const std::string &environment, const std::vector<Listed> &read)
{
    auto teach = [&read](Book &book)
    {
        bool changed = false;

        for (auto *list : {&book.sell, &book.old})
        {
            for (Price &price : *list)
            {
                auto told = std::ranges::find(read, price.id, &Listed::id);

                if (told != read.end() && (price.cents != told->cents || price.currency != told->currency || price.trial != told->trial))
                {
                    price.cents = told->cents;
                    price.currency = told->currency;
                    price.trial = told->trial;
                    changed = true;
                }
            }
        }

        return changed;
    };

    // Mostly nothing is new, and nobody waits for the settings then
    if (Book known = book_of(environment); teach(known))
    {
        change_book(database, environment, teach);
    }
}

/**
 * Is the free trial of a plan on
 */
bool ansekai::billing::prices::trial_on(const std::string &plan)
{
    json trials = ansekai::core::parse_json(ansekai::site::settings()->trials);

    return !trials.is_object() || !trials.contains(plan) || !trials[plan].is_boolean() || trials[plan].get<bool>();
}

int64_t ansekai::billing::prices::now_seconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
