#include "ansekai/jams/gifts.hpp"

#include "ansekai/auth/plan_store.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/billing.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/jams/codes.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <format>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kMaxMonths = 24;
constexpr int kPage = 50; // People in one go, then the limits of the jams have their turn again

#define ANSEKAI_ISO(column) "to_char(" column " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"
#define ANSEKAI_GIFT_TRIES "5" // Of one person whose gift fails, a minute apart. Then the gift is done without them

// Gifts to hand out now. $1 says whether payments run, balance waits for them
#define ANSEKAI_GIFT_DUE "f.done_at IS NULL AND f.cancelled_at IS NULL AND (NOT f.at_end OR f.begun_at IS NOT NULL OR j.ends_at <= now()) AND (f.cents = 0 OR $1::boolean)"

// Those the gift $1 is for and who didn't get it yet. Who joins after it began isn't one of them
#define ANSEKAI_GIFT_PEOPLE                                                                                                                                 \
    "FROM jam_gifts f JOIN jam_members m ON m.jam_id = f.jam_id LEFT JOIN jam_gift_people p ON p.gift_id = f.id AND p.user_id = m.user_id "                 \
    "WHERE f.id = $1 AND m.removed_at IS NULL AND m.joined_at <= f.begun_at AND (f.audience <> 'one' OR m.user_id = f.user_id) "                            \
    "AND (f.audience <> 'game' OR EXISTS (SELECT 1 FROM games g WHERE g.id = m.game_id AND g.deleted_at IS NULL)) "                                         \
    "AND (p.user_id IS NULL OR (p.outcome = 'failed' AND p.tries < " ANSEKAI_GIFT_TRIES "))"

#define ANSEKAI_GIFT_COUNT(outcomes) "(SELECT count(*) FROM jam_gift_people p WHERE p.gift_id = f.id AND " outcomes ")"
#define ANSEKAI_GIFT_ROW                                                                                                                                    \
    "f.id, f.plan, f.months, f.cents, f.audience, u.id, u.display_name, COALESCE(u.email, ''), f.at_end, " ANSEKAI_ISO("f.created_at") ", "                 \
    ANSEKAI_ISO("f.begun_at") ", " ANSEKAI_ISO("f.done_at") ", " ANSEKAI_ISO("f.cancelled_at") ", " ANSEKAI_GIFT_COUNT("p.outcome = 'given'") ", "          \
    ANSEKAI_GIFT_COUNT("p.outcome IN ('not_above', 'banned')") ", " ANSEKAI_GIFT_COUNT("p.outcome = 'failed' AND p.tries >= " ANSEKAI_GIFT_TRIES)           \
    " FROM jam_gifts f LEFT JOIN users u ON u.id = f.user_id "

namespace
{
    struct Gift
    {
        std::string id, jam_id, jam_name;
        std::string plan; // Empty for balance
        int months;
        int64_t cents;
        std::string given_by; // Empty when that admin is gone
    };

    // The mail about a gift, the only one its owner gets about it
    void tell(Database &database, const Gift &gift, const std::string &user_id, const std::string &source)
    {
        json values = {{"jam", gift.jam_name}};

        if (gift.plan.empty())
        {
            values["amount"] = std::format("${:.2f}", static_cast<double>(gift.cents) / 100.0);
        }
        else
        {
            values["plan"] = ansekai::auth::plan_label(gift.plan);
            values["months"] = gift.months;
            values["until"] = *database.query("SELECT to_char(ends_at AT TIME ZONE 'UTC', 'YYYY-MM-DD') FROM plan_gifts WHERE source = $1", {source}).front()[0];
        }

        ansekai::mail::send_to_user(database, user_id, ansekai::mail::templates::kJamGift, values);
    }

    // Give one person a gift and write down what became of it. Billing keeps the plan or the balance under a source, and gives nothing twice for the same
    // one: after a stop in between the next round asks for it again, hears that it is there, and writes the rest
    void give(Database &database, const Gift &gift, const std::string &user_id)
    {
        auto member = database.query("SELECT u.status = 'banned' AND (u.status_until IS NULL OR u.status_until > now()) FROM jam_members m JOIN users u ON u.id = m.user_id "
                                     "WHERE m.jam_id = $1 AND m.user_id = $2 AND m.removed_at IS NULL",
                                     {gift.jam_id, user_id});

        // Taken out of the jam since the page was read, or the account is gone
        if (member.empty())
        {
            return;
        }

        std::string source = "jam:" + gift.id + ":" + user_id;
        std::string outcome = "banned";

        if (*member.front()[0] != "t")
        {
            auto result = gift.plan.empty() ? ansekai::billing::give_balance(database, user_id, gift.cents, source)
                                            : ansekai::billing::give_plan(database, user_id, gift.plan, gift.months, gift.given_by, source);

            if (result == ansekai::billing::Gift::UnknownUser)
            {
                return;
            }

            if (result == ansekai::billing::Gift::Invalid)
            {
                throw std::runtime_error("this server doesn't give that now");
            }

            outcome = result == ansekai::billing::Gift::Done ? "given" : "not_above";
        }

        // The mail waits in the database too, so it is there exactly when this is
        Transaction transaction(database);

        database.query("INSERT INTO jam_gift_people (gift_id, user_id, outcome) VALUES ($1, $2, $3) ON CONFLICT (gift_id, user_id) DO UPDATE SET outcome = EXCLUDED.outcome, at = now()",
                       {gift.id, user_id, outcome});

        if (outcome == "given")
        {
            tell(database, gift, user_id, source);
        }

        transaction.commit();
    }

    // Hand a gift out to a page of people, true while more of them wait
    bool give_page(Database &database, const std::string &id, const std::stop_token &stop)
    {
        // From here on it can't be cancelled. Whether it is due is asked once more, the admin may have moved the end a moment ago
        auto rows = database.query("UPDATE jam_gifts f SET begun_at = COALESCE(f.begun_at, now()) FROM jams j WHERE f.id = $2 AND j.id = f.jam_id AND " ANSEKAI_GIFT_DUE
                                   " RETURNING f.id, f.jam_id, j.name, f.plan, f.months, f.cents, COALESCE(f.given_by::text, '')",
                                   {ansekai::billing::enabled() ? "true" : "false", id});

        if (rows.empty())
        {
            return false;
        }

        const Row &row = rows.front();
        Gift gift{*row[0], *row[1], *row[2], *row[3], std::stoi(*row[4]), std::stoll(*row[5]), *row[6]};
        auto people = database.query(std::format("SELECT m.user_id " ANSEKAI_GIFT_PEOPLE " AND (p.user_id IS NULL OR p.at < now() - interval '1 minute') "
                                                 "ORDER BY p.tries NULLS FIRST, m.joined_at, m.user_id LIMIT {}",
                                                 kPage),
                                     {id});

        for (const Row &person : people)
        {
            // Payments that were turned off meanwhile, the rest gets its balance once they run again
            if (stop.stop_requested() || (gift.plan.empty() && !ansekai::billing::enabled()))
            {
                return false;
            }

            // One that fails is tried again later and keeps nobody else back
            try
            {
                give(database, gift, *person[0]);
            }
            catch (const std::exception &error)
            {
                std::cerr << "a gift for a game jam didn't reach " << *person[0] << ": " << error.what() << std::endl;
                database.query("INSERT INTO jam_gift_people (gift_id, user_id, outcome) SELECT $1::uuid, id, 'failed' FROM users WHERE id = $2 "
                               "ON CONFLICT (gift_id, user_id) DO UPDATE SET tries = jam_gift_people.tries + 1, at = now()",
                               {id, *person[0]});
            }
        }

        if (people.size() == kPage)
        {
            return true;
        }

        database.query("UPDATE jam_gifts SET done_at = now() WHERE id = $1 AND NOT EXISTS (SELECT 1 " ANSEKAI_GIFT_PEOPLE ")", {id});

        return false;
    }

    json gift_json(const Row &row)
    {
        auto or_null = [](const ansekai::db::Value &value) { return value ? json(*value) : json(nullptr); };

        return {{"id", *row[0]},
                {"plan", row[1]->empty() ? json(nullptr) : json(*row[1])},
                {"months", std::stoi(*row[2])},
                {"cents", std::stoll(*row[3])},
                {"audience", *row[4]},
                {"person", row[5] ? json{{"userId", *row[5]}, {"name", *row[6]}, {"email", *row[7]}} : json(nullptr)},
                {"atEnd", *row[8] == "t"},
                {"createdAt", *row[9]},
                {"begunAt", or_null(row[10])},
                {"doneAt", or_null(row[11])},
                {"cancelledAt", or_null(row[12])},
                {"given", std::stoll(*row[13])},
                {"skipped", std::stoll(*row[14])}, // They have the plan or a better one, or are banned
                {"failed", std::stoll(*row[15])}};
    }

    json one_gift(Database &database, const std::string &id)
    {
        return gift_json(database.query("SELECT " ANSEKAI_GIFT_ROW "WHERE f.id = $1", {id}).front());
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // A whole number in its bounds, empty for anything else
    std::optional<int64_t> number_field(const json &body, const char *name, int64_t least, int64_t most)
    {
        auto field = body.find(name);

        if (field == body.end() || !field->is_number_integer())
        {
            return std::nullopt;
        }

        auto number = field->get<int64_t>();

        return number >= least && number <= most ? std::optional(number) : std::nullopt;
    }

    // The gifts of a jam, the newest first
    Response list(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        std::string id = request.query_value("id");
        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(id) || database.query("SELECT 1 FROM jams WHERE id = $1", {id}).empty())
        {
            return error_response(404, "unknown_jam");
        }

        json gifts = json::array();

        for (const Row &row : database.query("SELECT " ANSEKAI_GIFT_ROW "WHERE f.jam_id = $1 ORDER BY f.created_at DESC, f.id LIMIT 500", {id}))
        {
            gifts.push_back(gift_json(row));
        }

        // Balance belongs to the payments that run, without them there is none to give
        return {.body = json{{"gifts", gifts}, {"balance", ansekai::billing::enabled()}}.dump()};
    }

    Response add(const Request &request)
    {
        auto admin = ansekai::site::admin_of(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || (body.contains("atEnd") && !body["atEnd"].is_boolean()))
        {
            return error_response(400, "invalid_request");
        }

        std::string jam = text_field(body, "id");
        std::string plan = text_field(body, "plan");
        std::string audience = text_field(body, "audience");
        std::string person = text_field(body, "userId");
        auto months = number_field(body, "months", 1, kMaxMonths);
        auto cents = number_field(body, "cents", ansekai::billing::kMinGiftCents, ansekai::billing::kMaxGiftCents);
        bool at_end = body.value("atEnd", false);
        bool balance = body.contains("cents");

        // One of the two, a plan or balance
        if (balance == body.contains("plan") || (!balance && (!ansekai::auth::choosable_plan(plan) || !ansekai::auth::paid_plan(plan) || !months)))
        {
            return error_response(400, "invalid_gift");
        }

        if (balance && !cents)
        {
            return error_response(400, "invalid_amount");
        }

        // For one person only now: who gets something at the end is decided when it is there
        if ((audience != "all" && audience != "game" && audience != "one") || (audience == "one") != body.contains("userId") || (audience == "one" && at_end))
        {
            return error_response(400, "invalid_audience");
        }

        if (balance && !ansekai::billing::enabled())
        {
            return error_response(409, "payments_off");
        }

        auto &database = ansekai::db::thread_connection();
        std::string id;

        {
            Transaction transaction(database);

            // A gift that waits for the end of a jam keeps its plan from being deleted, so the plan is held until the gift is there
            if (!balance && !ansekai::auth::plan_store::hold(database, plan))
            {
                return error_response(400, "invalid_gift");
            }

            // Held, so two presses of the same button come one after the other
            auto rows = is_uuid(jam) ? database.query("SELECT ends_at <= now() FROM jams WHERE id = $1 FOR NO KEY UPDATE", {jam}) : ansekai::db::Rows();

            if (rows.empty())
            {
                return error_response(404, "unknown_jam");
            }

            if (at_end && *rows.front()[0] == "t")
            {
                return error_response(409, "jam_over");
            }

            if (audience == "one" && (!is_uuid(person) || database.query("SELECT 1 FROM jam_members WHERE jam_id = $1 AND user_id = $2 AND removed_at IS NULL", {jam, person}).empty()))
            {
                return error_response(404, "unknown_member");
            }

            // An answer that got lost makes somebody press again, and everybody would have it twice
            std::string months_text = std::to_string(balance ? 0 : *months);
            std::string cents_text = std::to_string(balance ? *cents : 0);
            ansekai::db::Value who = audience == "one" ? ansekai::db::Value(person) : std::nullopt;

            if (!database.query("SELECT 1 FROM jam_gifts WHERE jam_id = $1 AND plan = $2 AND months = $3::int AND cents = $4::bigint AND audience = $5 AND user_id IS NOT DISTINCT FROM $6::uuid "
                                "AND at_end = $7::boolean AND cancelled_at IS NULL AND created_at > now() - interval '1 minute'",
                                {jam, plan, months_text, cents_text, audience, who, at_end ? "true" : "false"})
                     .empty())
            {
                return error_response(409, "same_gift");
            }

            id = *database.query("INSERT INTO jam_gifts (jam_id, plan, months, cents, audience, user_id, at_end, given_by) VALUES ($1, $2, $3::int, $4::bigint, $5, $6::uuid, $7::boolean, $8) RETURNING id",
                                 {jam, plan, months_text, cents_text, audience, who, at_end ? "true" : "false", admin->id})
                      .front()[0];
            transaction.commit();
        }

        // Handed out by the thread of the jams, however many people there are
        ansekai::jams::settle_soon();

        return {.status = 201, .body = json{{"gift", one_gift(database, id)}}.dump()};
    }

    // Take back a gift that waits for the end of its jam
    Response cancel(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        std::string id = text_field(body, "giftId");

        if (!is_uuid(id) || database.query("SELECT 1 FROM jam_gifts WHERE id = $1", {id}).empty())
        {
            return error_response(404, "unknown_gift");
        }

        database.query("UPDATE jam_gifts SET cancelled_at = now() WHERE id = $1 AND begun_at IS NULL AND cancelled_at IS NULL", {id});

        json gift = one_gift(database, id);

        // Somebody may have it already
        if (gift["cancelledAt"].is_null())
        {
            return error_response(409, "gift_begun");
        }

        return {.body = json{{"gift", gift}}.dump()};
    }
} // namespace

/**
 * Hand out what is due
 */
bool ansekai::jams::gifts::work(Database &database, const std::stop_token &stop)
{
    bool more = false;

    for (const Row &row : database.query("SELECT f.id FROM jam_gifts f JOIN jams j ON j.id = f.jam_id WHERE " ANSEKAI_GIFT_DUE " ORDER BY f.created_at, f.id", {ansekai::billing::enabled() ? "true" : "false"}))
    {
        // A page of each in turn, a gift to a whole jam doesn't hold back the one for a single person
        more = give_page(database, *row[0], stop) || more;
    }

    return more;
}

/**
 * Add the routes
 */
void ansekai::jams::gifts::add_routes(Router &router)
{
    router.add("GET", "/api/admin/jams/gifts", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/gift", [](const Request &request) { return add(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/gift/cancel", [](const Request &request) { return cancel(request); }, RouteMode::Blocking);
}
