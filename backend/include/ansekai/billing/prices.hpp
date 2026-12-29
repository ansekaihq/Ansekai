#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The prices of Paddle the plans are sold for. They live in site_settings.prices, one book for each environment: what is sold, and what was sold before,
// because a subscription keeps the price it began with. A price belongs for good to the plan and interval it was first saved for: Paddle only tells the price of
// a subscription, so a price that moved to another plan would move everybody who pays it
namespace ansekai::billing::prices
{
    // Time that costs nothing at the beginning of a subscription, like 14 days
    struct Trial
    {
        std::string interval; // day, week, month or year
        int frequency = 0;

        bool operator==(const Trial &) const = default;
    };

    struct Price
    {
        std::string plan;
        std::string interval; // month or year
        std::string id;
        std::string again = {};             // The same price without its trial, for an account that had a subscription before; empty when there is none
        std::optional<int64_t> cents = {};  // What Paddle takes for it, empty until Paddle was asked. The one without the trial costs the same
        std::string currency = {};
        std::optional<Trial> trial = {};
        int64_t replaced_at = 0; // Seconds since 1970 when it was sold last, 0 for one that is sold and for one from before this was kept

        bool is(std::string_view code) const;
    };

    struct Book
    {
        std::vector<Price> sell; // One at most for a plan and interval, also of plans that aren't sold any more
        std::vector<Price> old;  // The one that was replaced last stands first
        bool imported = false;   // The list of the env file was read, or the admin wrote something: the env file has no word here any more
    };

    // A price as Paddle has it
    struct Listed
    {
        std::string id;
        std::string name; // Its product and its own name
        int64_t cents = 0;
        std::string currency;
        std::string interval; // Empty for one that doesn't renew
        int frequency = 0;
        std::optional<Trial> trial;
        bool active = false;
    };

    Book book_from(const nlohmann::json &prices, const std::string &environment);
    void put_book(nlohmann::json &prices, const std::string &environment, const Book &book);

    // The book of an environment as the settings of this server have it
    Book book_of(const std::string &environment);

    // Is this a code of Paddle at all, it becomes a part of an address
    bool valid_code(std::string_view code);

    Listed listed(const nlohmann::json &price);
    nlohmann::json trial_json(const std::optional<Trial> &trial);

    // Payments of an environment run while its keys are there and it sells something or did: whoever pays has to be heard and can cancel, whatever is sold now
    bool runs(const std::string &environment);

    // It sells while a plan that is sold has a price there: for the checkout, the prices of the site and turning it on
    bool sells(const std::string &environment);

    // The prices of plans that are sold
    std::vector<Price> sold(const std::string &environment);

    const Price *price_for(const Book &book, std::string_view plan, std::string_view interval);

    // The price with this code, sold now or before
    const Price *price_with(const Book &book, std::string_view code);

    // Can a subscription begin with this price: it is sold, or was until a day ago. A checkout that stood open then still ends well
    bool still_sold(const Book &book, const Price &price, int64_t now);

    // Who has this code already when it isn't this plan and interval
    const Price *owner_of(const Book &book, std::string_view code, std::string_view plan, std::string_view interval);

    // Sell a plan for another price, or for none. The one before becomes old
    void replace(Book &book, const std::string &plan, const std::string &interval, const std::optional<Price> &next, int64_t now);

    // The newest price a plan ever had for an interval whose amount is known
    const Price *last_known(const Book &book, std::string_view plan, std::string_view interval);

    // Prices as the site shows them: {plan: {interval: {cents, currency, trial}}}, those without an amount are left out
    nlohmann::json offers(const std::vector<Price> &prices);

    // Read a list of the env file, plan:interval:price_id split by commas with the price without the trial as a fourth part. What can't be sold is left out and
    // named in `left_out`, a line nobody looks at any more must not keep a server from starting
    std::vector<Price> read_list(const std::string &list, const Book &book, std::vector<std::string> &left_out);

    // Take the list of the env file into the database, once for each environment and only on the main
    void take_over(db::Database &database, const std::string &environment, const std::string &list);

    // Keep what Paddle takes for these prices with them
    void learn(db::Database &database, const std::string &environment, const std::vector<Listed> &read);

    // Is the free trial of a plan on, the admin turns it off; the trial itself and its length are part of the price in Paddle
    bool trial_on(const std::string &plan);

    int64_t now_seconds();
} // namespace ansekai::billing::prices
