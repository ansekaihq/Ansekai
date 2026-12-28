#include "ansekai/jams/jams.hpp"

#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/jams/codes.hpp"
#include "ansekai/jams/itch.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/site/hero.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <optional>
#include <string_view>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::jams::itch::Problem;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kPageSize = 50;
constexpr std::size_t kMaxName = 80;
constexpr std::size_t kMaxPage = 300;
constexpr std::size_t kMaxAbout = 300; // Letters, each has at most four bytes
constexpr std::size_t kMaxLogo = 400 * 1024;
constexpr int kMaxSeats = 10000;
constexpr int kMaxLoops = 20;
constexpr int kMaxLoopTicks = 60;
constexpr int kMaxRoomTicks = 128;
constexpr int kMaxRooms = 1000;
constexpr ansekai::limits::Rule kTries{ansekai::limits::Scope::AnyIp, 60, 10, 0};   // Joining, for each account: a code can't be guessed. Moving a game too
constexpr ansekai::limits::Rule kLooks{ansekai::limits::Scope::SameIp, 60, 1200, 0}; // The public page of a jam, for each address: a whole jam may sit behind one
constexpr ansekai::limits::Rule kAsks{ansekai::limits::Scope::AnyIp, 60, 20, 0};    // Pages of itch.io the admin looks up

namespace
{
    ansekai::limits::Limiter limiter;
    const ansekai::core::Config *config = nullptr;

#define ANSEKAI_ISO(column) "to_char(" column " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"
#define ANSEKAI_JAM_MEMBERS "(SELECT count(*) FROM jam_members m WHERE m.jam_id = j.id AND m.removed_at IS NULL)"
#define ANSEKAI_JAM_ROW                                                                                                                                                          \
    "j.id, j.slug, j.name, j.page, j.loops, j.loop_ticks, j.room_ticks, j.rooms, j.seats, " ANSEKAI_JAM_MEMBERS ", j.open, " ANSEKAI_ISO("j.ends_at") ", " \
    "j.ends_at <= now(), j.code, " ANSEKAI_ISO("j.created_at") ", j.about, j.shown, j.scene, (extract(epoch FROM j.logo_at) * 1000)::bigint, j.let_in"
    constexpr std::size_t kJamColumns = 20;

// Since when an account is in a jam, and the game in its place there
#define ANSEKAI_JOINED ANSEKAI_ISO("m.joined_at") ", g.id, g.name, g.locked_at IS NOT NULL"
#define ANSEKAI_PLACE_GAME "LEFT JOIN games g ON g.id = m.game_id AND g.deleted_at IS NULL "

    struct Jam
    {
        std::string id, slug, name, page;
        json limits;
        int seats, members;
        bool open;
        std::string ends_at;
        bool over;
        std::string code, created_at, about;
        bool shown;
        std::string scene, logo; // The logo by the moment it came
        int let_in;

        const char *state() const
        {
            return over ? "over" : !open ? "closed" : members >= seats ? "full" : "open";
        }
    };

    Jam jam_from(const Row &row)
    {
        return {*row[0],
                *row[1],
                *row[2],
                *row[3],
                {{"loops", std::stoi(*row[4])}, {"loopTicks", std::stoi(*row[5])}, {"roomTicks", std::stoi(*row[6])}, {"rooms", std::stoi(*row[7])}},
                std::stoi(*row[8]),
                std::stoi(*row[9]),
                *row[10] == "t",
                *row[11],
                *row[12] == "t",
                *row[13],
                *row[14],
                *row[15],
                *row[16] == "t",
                *row[17],
                row[18] ? *row[18] : "",
                std::stoi(*row[19])};
    }

    std::optional<Jam> jam_where(Database &database, const char *column, const std::string &value)
    {
        auto rows = database.query(std::format("SELECT " ANSEKAI_JAM_ROW " FROM jams j WHERE j.{} = $1", column), {value});

        return rows.empty() ? std::nullopt : std::optional(jam_from(rows.front()));
    }

    json limits_of(const std::optional<ansekai::auth::Plan> &plan)
    {
        return {{"loops", plan ? plan->max_loops : 0}, {"loopTicks", plan ? plan->max_tick_rate : 0}, {"roomTicks", plan ? plan->max_room_tick_rate : 0}, {"rooms", plan ? plan->max_rooms : 0}};
    }

    json logo_of(const Jam &jam)
    {
        return jam.logo.empty() ? json(nullptr) : json("/api/jam/logo?slug=" + jam.slug + "&v=" + jam.logo);
    }

    // What anyone sees of a jam. Its code isn't part of it
    json public_json(const Jam &jam)
    {
        return {{"slug", jam.slug}, {"name", jam.name}, {"page", jam.page}, {"about", jam.about}, {"scene", jam.scene}, {"logo", logo_of(jam)}, {"itch", !ansekai::jams::itch::slug_of(jam.page).empty()}, {"limits", jam.limits}, {"endsAt", jam.ends_at}, {"state", jam.state()}};
    }

    json admin_json(const Jam &jam)
    {
        json body = public_json(jam);

        body.erase("state");
        body["id"] = jam.id;
        body["seats"] = jam.seats;
        body["members"] = jam.members;
        body["code"] = ansekai::jams::written(jam.code);
        body["link"] = config->public_url + ansekai::jams::path_of(jam.slug, ansekai::jams::written(jam.code));
        body["letIn"] = jam.let_in; // Accounts its code made while pre-registration is on, it stops at the places
        body["open"] = jam.open;
        body["over"] = jam.over;
        body["shown"] = jam.shown;
        body["createdAt"] = jam.created_at;

        return body;
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // Bytes go to PostgreSQL and back as hex, a text value can't hold every byte
    std::string hex_of(std::string_view bytes)
    {
        constexpr std::string_view kDigits = "0123456789abcdef";
        std::string text;

        text.reserve(bytes.size() * 2);

        for (unsigned char byte : bytes)
        {
            text.push_back(kDigits[byte >> 4]);
            text.push_back(kDigits[byte & 0xf]);
        }

        return text;
    }

    std::string bytes_of(std::string_view hex)
    {
        auto digit = [](char sign) { return sign >= 'a' ? sign - 'a' + 10 : sign - '0'; };
        std::string bytes;

        bytes.reserve(hex.size() / 2);

        for (std::size_t at = 0; at + 1 < hex.size(); at += 2)
        {
            bytes.push_back(static_cast<char>(digit(hex[at]) << 4 | digit(hex[at + 1])));
        }

        return bytes;
    }

    std::string trimmed(const std::string &text)
    {
        std::size_t first = text.find_first_not_of(" \t\r\n");

        return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    }

    // A whole number in its bounds, empty for anything else
    std::optional<int> number_field(const json &body, const char *name, int least, int most)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        if (!body.is_object() || field == body.end() || !field->is_number_integer())
        {
            return std::nullopt;
        }

        int64_t number = field->get<int64_t>();

        return number >= least && number <= most ? std::optional(static_cast<int>(number)) : std::nullopt;
    }

    std::optional<Response> too_often(const std::string &who, const ansekai::limits::Rule &rule, const std::string &ip = "")
    {
        auto verdict = limiter.check(who, {.rules = {rule}, .allow = {}, .block = {}}, ip);

        return verdict.status == 0 ? std::nullopt : std::optional(Response{.status = 429, .body = json{{"error", "too_many_requests"}, {"retryAfter", verdict.retry_after}}.dump()});
    }

    json joined_json(const Row &row, std::size_t first)
    {
        json game = row[first + 1] ? json{{"id", *row[first + 1]}, {"name", *row[first + 2]}, {"locked", *row[first + 3] == "t"}} : json(nullptr);

        return {{"at", *row[first]}, {"game", game}};
    }

    // The place of an account in a jam that runs
    struct Standing
    {
        json place; // For the panel. Its limits are what a game in it has: of each the higher one of the plan and the jam
        std::string slug, ends_at, game;
        bool gives; // Something the plan doesn't have: a game more or a higher limit
    };

    std::vector<Standing> standings(Database &database, const std::string &user_id, const ansekai::auth::Plan &plan)
    {
        std::vector<Standing> list;
        json own = limits_of(plan);

        for (const Row &row : database.query("SELECT " ANSEKAI_JAM_ROW ", " ANSEKAI_JOINED " FROM jam_members m JOIN jams j ON j.id = m.jam_id " ANSEKAI_PLACE_GAME
                                             "WHERE m.user_id = $1 AND m.removed_at IS NULL AND j.ends_at > now() ORDER BY m.joined_at, j.id",
                                             {user_id}))
        {
            Jam jam = jam_from(row);
            json limits = own;
            const auto &game = row[kJamColumns + 1];

            for (auto &[name, value] : limits.items())
            {
                value = std::max(value.get<int>(), jam.limits[name].get<int>());
            }

            list.push_back({.place = {{"slug", jam.slug}, {"name", jam.name}, {"scene", jam.scene}, {"logo", logo_of(jam)}, {"endsAt", jam.ends_at}, {"limits", limits},
                                      {"game", game ? json{{"id", *game}, {"name", *row[kJamColumns + 2]}} : json(nullptr)}},
                            .slug = jam.slug,
                            .ends_at = jam.ends_at,
                            .game = game.value_or(""),
                            .gives = plan.game_limit.has_value() || limits != own});
        }

        return list;
    }

    Response show_public(const Request &request)
    {
        if (auto refused = too_often("jam page", kLooks, request.peer))
        {
            return *refused;
        }

        std::string slug = request.query_value("slug");
        auto jam = ansekai::jams::valid_slug(slug) ? jam_where(ansekai::db::thread_connection(), "slug", slug) : std::nullopt;

        if (!jam)
        {
            return error_response(404, "unknown_jam");
        }

        json body = public_json(*jam);

        body["free"] = limits_of(ansekai::auth::find_plan("solo"));
        body["shown"] = jam->shown;
        body["members"] = jam->members; // How many joined with this server, never who

        return {.body = body.dump()};
    }

    // Anyone may see the logo of a jam. It is a picture and nothing else, whatever somebody made of its bytes
    Response show_logo(const Request &request)
    {
        if (auto refused = too_often("jam page", kLooks, request.peer))
        {
            return *refused;
        }

        std::string slug = request.query_value("slug");
        auto rows = ansekai::jams::valid_slug(slug) ? ansekai::db::thread_connection().query("SELECT encode(logo, 'hex'), logo_type FROM jams WHERE slug = $1 AND logo IS NOT NULL", {slug}) : ansekai::db::Rows();

        if (rows.empty())
        {
            return error_response(404, "not_found");
        }

        return {.content_type = *rows.front()[1],
                .body = bytes_of(*rows.front()[0]),
                .headers = {{"Cache-Control", "public, max-age=31536000, immutable"}, {"X-Content-Type-Options", "nosniff"}, {"Content-Security-Policy", "default-src 'none'; sandbox"}}};
    }

    // The jams the landing names, those that take people first
    Response show_shown(const Request &request)
    {
        if (auto refused = too_often("jam page", kLooks, request.peer))
        {
            return *refused;
        }

        json jams = json::array();

        for (const Row &row : ansekai::db::thread_connection().query("SELECT " ANSEKAI_JAM_ROW " FROM jams j WHERE j.shown AND j.ends_at > now() ORDER BY NOT j.open, j.created_at DESC LIMIT 6"))
        {
            jams.push_back(public_json(jam_from(row)));
        }

        return {.body = json{{"jams", jams}, {"free", limits_of(ansekai::auth::find_plan("solo"))}}.dump()};
    }

    Response show_mine(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();
        json jams = json::array();

        // Those it is in come first, one that is over is only there for who was in it
        for (const Row &row : database.query("SELECT " ANSEKAI_JAM_ROW ", " ANSEKAI_JOINED " FROM jams j LEFT JOIN jam_members m ON m.jam_id = j.id AND m.user_id = $1 AND m.removed_at IS NULL " ANSEKAI_PLACE_GAME
                                             "WHERE m.user_id IS NOT NULL OR (j.open AND j.ends_at > now()) ORDER BY j.ends_at <= now(), m.user_id IS NULL, j.created_at DESC LIMIT 100",
                                             {user->id}))
        {
            json jam = public_json(jam_from(row));

            jam["joined"] = row[kJamColumns] ? joined_json(row, kJamColumns) : json(nullptr);
            jams.push_back(std::move(jam));
        }

        auto plan = ansekai::auth::find_plan(user->plan);

        return {.body = json{{"jams", jams},
                             {"gameLimit", plan && plan->game_limit ? json(*plan->game_limit) : json(nullptr)},
                             {"plan", limits_of(plan)}}
                            .dump()};
    }

    Response join(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);
        json body = ansekai::core::parse_json(request.body);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (!user->hold.empty())
        {
            return error_response(403, "account_suspended");
        }

        if (auto refused = too_often("jam join " + user->id, kTries))
        {
            return *refused;
        }

        auto &database = ansekai::db::thread_connection();
        std::string slug = text_field(body, "slug");
        std::string code = trimmed(text_field(body, "code"));
        auto jam = ansekai::jams::valid_slug(slug) ? jam_where(database, "slug", slug) : std::nullopt;

        if (!jam)
        {
            return error_response(404, "unknown_jam");
        }

        // How the account is in it already, empty when it isn't
        auto mine = [&]() -> std::optional<Response>
        {
            auto rows = database.query("SELECT " ANSEKAI_JOINED ", m.removed_at IS NOT NULL FROM jam_members m " ANSEKAI_PLACE_GAME "WHERE m.jam_id = $1 AND m.user_id = $2", {jam->id, user->id});

            if (rows.empty())
            {
                return std::nullopt;
            }

            return *rows.front()[4] == "t" ? error_response(409, "removed") : Response{.body = json{{"joined", joined_json(rows.front(), 0)}}.dump()};
        };

        if (auto already = mine())
        {
            return *already;
        }

        if (std::string_view state = jam->state(); state != "open")
        {
            return error_response(409, state == "over" ? "jam_over" : state == "full" ? "jam_full" : "jam_closed");
        }

        if (!ansekai::jams::same_code(jam->code, code))
        {
            return error_response(403, "wrong_code");
        }

        try
        {
            Transaction transaction(database);

            // Held until the end, two who want the last place come one after the other
            auto rows = database.query("SELECT open AND ends_at > now(), seats FROM jams WHERE id = $1 FOR UPDATE", {jam->id});

            if (rows.empty() || *rows.front()[0] != "t")
            {
                return error_response(409, "jam_closed");
            }

            // The same account from two places at once: the first one has the place by now, maybe the last there was
            if (auto already = mine())
            {
                return *already;
            }

            if (std::stoi(*database.query("SELECT count(*) FROM jam_members WHERE jam_id = $1 AND removed_at IS NULL", {jam->id}).front()[0]) >= std::stoi(*rows.front()[1]))
            {
                return error_response(409, "jam_full");
            }

            database.query("INSERT INTO jam_members (jam_id, user_id, way) VALUES ($1, $2, 'code')", {jam->id, user->id});
            transaction.commit();
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }

            // The same account twice at once came in with the first
        }

        // The place is free, which game goes into it is up to the account. The jam may be gone again by now
        return mine().value_or(error_response(404, "unknown_jam"));
    }

    // Which jam a game is for: it goes into the place of a jam the account is in, from the plan or from the place of another jam, or back to the plan
    Response pick(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);
        json body = ansekai::core::parse_json(request.body);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("slug") || (!body["slug"].is_null() && !body["slug"].is_string()))
        {
            return error_response(400, "invalid_request");
        }

        if (!user->hold.empty())
        {
            return error_response(403, "account_suspended");
        }

        if (auto refused = too_often("jam game " + user->id, kTries))
        {
            return *refused;
        }

        auto &database = ansekai::db::thread_connection();
        std::string id = text_field(body, "gameId");
        bool to_plan = body["slug"].is_null();

        {
            Transaction transaction(database);
            std::string plan;
            int before = ansekai::games::locked_game_count(database, user->id, plan);

            if (!is_uuid(id) || database.query("SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {id, user->id}).empty())
            {
                return error_response(404, "game_not_found");
            }

            id = ansekai::db::id(id);

            auto place = to_plan ? std::nullopt : ansekai::jams::place_of(database, user->id, body["slug"].get<std::string>());

            if (!to_plan && !place)
            {
                return error_response(404, "unknown_jam");
            }

            ansekai::jams::put(database, user->id, place ? place->jam_id : "", id);

            // One more for the plan needs room in it, nothing is stopped without its owner knowing. Leaving here undoes the move
            auto limit = ansekai::auth::find_plan(plan)->game_limit;
            int after = ansekai::games::locked_game_count(database, user->id, plan);

            if (limit && after > *limit && after > before)
            {
                return {.status = 409, .body = json{{"error", "game_limit"}, {"game", place ? json{{"id", place->game_id}, {"name", place->game_name}} : json(nullptr)}}.dump()};
            }

            transaction.commit();
        }

        ansekai::jams::settle(database, user->id);

        return {.body = json{{"jam", body["slug"]}}.dump()};
    }

    Response list(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        json jams = json::array();

        for (const Row &row : database.query("SELECT " ANSEKAI_JAM_ROW " FROM jams j ORDER BY j.created_at DESC LIMIT 500"))
        {
            jams.push_back(admin_json(jam_from(row)));
        }

        return {.body = json{{"jams", jams}, {"free", limits_of(ansekai::auth::find_plan("solo"))}}.dump()};
    }

    // The body of a request of the admin, or what is wrong with it
    std::optional<Response> refuse_admin(const Request &request, const json &body)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        return !ansekai::auth::is_json(request) || !body.is_object() ? std::optional(error_response(400, "invalid_request")) : std::nullopt;
    }

    Response problem_response(Problem problem)
    {
        return problem == Problem::Unreachable ? error_response(503, "itch_unreachable")
               : problem == Problem::Blocked   ? error_response(409, "itch_blocked")
                                               : error_response(400, "not_a_jam_page");
    }

    Response look(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (auto refused = refuse_admin(request, body))
        {
            return *refused;
        }

        if (auto refused = too_often("jam look", kAsks))
        {
            return *refused;
        }

        std::string slug = ansekai::jams::itch::slug_of(trimmed(text_field(body, "page")));

        if (slug.empty())
        {
            return error_response(400, "not_a_jam_page");
        }

        auto found = ansekai::jams::itch::look(slug);

        if (!found)
        {
            return problem_response(found.error());
        }

        // The name in our link: the one of itch.io as far as it fits
        std::string own = found->slug.substr(0, 40);

        std::ranges::replace(own, '_', '-');
        own = own.substr(std::min(own.find_first_not_of('-'), own.size()));
        own = own.substr(0, own.find_last_not_of('-') + 1);

        return {.body = json{{"name", found->name}, {"slug", own}, {"endsAt", found->ends_at}}.dump()};
    }

    // A time as the panel sends it. PostgreSQL knows whether the day exists
    bool looks_like_time(const std::string &text)
    {
        constexpr std::string_view kShape = "0000-00-00T00:00";

        if (text.size() < kShape.size() + 1 || text.size() > 35 || (!text.ends_with('Z') && text.find('+', 16) == std::string::npos && text.find('-', 16) == std::string::npos))
        {
            return false;
        }

        for (std::size_t index = 0; index < kShape.size(); index++)
        {
            if (kShape[index] == '0' ? std::isdigit(static_cast<unsigned char>(text[index])) == 0 : text[index] != kShape[index])
            {
                return false;
            }
        }

        return std::ranges::all_of(text.substr(kShape.size()), [](char sign) { return std::isdigit(static_cast<unsigned char>(sign)) != 0 || std::string_view(":.+-Z").contains(sign); });
    }

    Response save(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (auto refused = refuse_admin(request, body))
        {
            return *refused;
        }

        auto &database = ansekai::db::thread_connection();
        std::string id = text_field(body, "id");
        std::string slug = trimmed(text_field(body, "slug"));
        std::string name = trimmed(text_field(body, "name"));
        std::string page = trimmed(text_field(body, "page"));
        std::string about = trimmed(text_field(body, "about"));
        std::string scene = text_field(body, "scene");
        std::string ends = trimmed(text_field(body, "endsAt"));
        json limits = body.contains("limits") && body["limits"].is_object() ? body["limits"] : json::object();
        auto loops = number_field(limits, "loops", 0, kMaxLoops);
        auto loop_ticks = number_field(limits, "loopTicks", 0, kMaxLoopTicks);
        auto room_ticks = number_field(limits, "roomTicks", 0, kMaxRoomTicks);
        auto rooms = number_field(limits, "rooms", 0, kMaxRooms);
        auto seats = number_field(body, "seats", 1, kMaxSeats);
        bool open = body.contains("open") && body["open"].is_boolean() ? body["open"].get<bool>() : true;
        bool shown = body.contains("shown") && body["shown"].is_boolean() && body["shown"].get<bool>();
        std::optional<Jam> before = id.empty() ? std::nullopt : is_uuid(id) ? jam_where(database, "id", id) : std::nullopt;

        if (!id.empty() && !before)
        {
            return error_response(404, "unknown_jam");
        }

        if (!ansekai::jams::valid_slug(slug))
        {
            return error_response(400, "invalid_slug");
        }

        if (name.empty() || name.size() > kMaxName * 4 || std::ranges::any_of(name, [](unsigned char letter) { return letter < 0x20 || letter == 0x7f; }))
        {
            return error_response(400, "invalid_name");
        }

        if (page.size() > kMaxPage || (!page.empty() && (!page.starts_with("https://") || page.size() < 12 || std::ranges::any_of(page, [](unsigned char letter) { return letter <= 0x20 || letter == 0x7f || letter == '"' || letter == '<' || letter == '>'; }))))
        {
            return error_response(400, "invalid_page");
        }

        if (about.size() > kMaxAbout * 4 || std::ranges::any_of(about, [](unsigned char letter) { return letter < 0x20 || letter == 0x7f; }))
        {
            return error_response(400, "invalid_about");
        }

        // The panel knows its pictures by name, a name it doesn't know any more shows the first one
        if (scene.size() > 40 || !std::ranges::all_of(scene, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9') || sign == '-'; }))
        {
            return error_response(400, "invalid_scene");
        }

        // Rooms tick at a power of two
        if (!loops || !loop_ticks || !room_ticks || !rooms || (*room_ticks & (*room_ticks - 1)) != 0)
        {
            return error_response(400, "invalid_limits");
        }

        if (!seats)
        {
            return error_response(400, "invalid_seats");
        }

        // An address on itch.io has to be one of a jam there
        if ((page.starts_with("https://itch.io/") || page.starts_with("https://www.itch.io/")) && ansekai::jams::itch::slug_of(page).empty())
        {
            return error_response(400, "not_a_jam_page");
        }

        try
        {
            // A jam that is over keeps its end when only its words change
            bool end_is_fine = looks_like_time(ends) && database.query("SELECT $1::timestamptz < now() + interval '3 years' AND ($1::timestamptz > now() OR $1::timestamptz = $2::timestamptz)",
                                                                        {ends, before ? ansekai::db::Value(before->ends_at) : std::nullopt})
                                                                   .front()[0]
                                                                   .value_or("f")
                                                                   .starts_with("t");

            if (!end_is_fine)
            {
                return error_response(400, "invalid_end");
            }
        }
        catch (const DatabaseError &)
        {
            return error_response(400, "invalid_end");
        }

        try
        {
            if (before)
            {
                // Who was told about the old end hears of the new one again. The number on itch.io is only for an older version, another page has another one
                database.query("WITH old AS (SELECT ends_at FROM jams WHERE id = $1), moved AS (UPDATE jam_members SET told = 0 WHERE jam_id = $1 AND (SELECT ends_at FROM old) <> $10::timestamptz) "
                               "UPDATE jams SET slug = $2, name = $3, page = $4, itch_jam_id = CASE WHEN page = $4 THEN itch_jam_id END, loops = $5::int, loop_ticks = $6::int, room_ticks = $7::int, rooms = $8::int, seats = $9::int, "
                               "ends_at = $10::timestamptz, open = $11::boolean, about = $12, shown = $13::boolean, scene = $14 WHERE id = $1",
                               {before->id, slug, name, page, std::to_string(*loops), std::to_string(*loop_ticks), std::to_string(*room_ticks), std::to_string(*rooms), std::to_string(*seats), ends,
                                open ? "true" : "false", about, shown ? "true" : "false", scene});
            }
            else
            {
                id = *database.query("INSERT INTO jams (slug, name, page, loops, loop_ticks, room_ticks, rooms, seats, ends_at, open, code, about, shown, scene) "
                                     "VALUES ($1, $2, $3, $4::int, $5::int, $6::int, $7::int, $8::int, $9::timestamptz, $10::boolean, $11, $12, $13::boolean, $14) RETURNING id",
                                     {slug, name, page, std::to_string(*loops), std::to_string(*loop_ticks), std::to_string(*room_ticks), std::to_string(*rooms), std::to_string(*seats), ends,
                                      open ? "true" : "false", ansekai::jams::new_code(), about, shown ? "true" : "false", scene})
                          .front()[0];
            }
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }

            return error_response(409, "slug_taken");
        }

        // Everybody who is in it gets the change, the admin doesn't wait for all of them
        ansekai::jams::settle_soon();

        return {.status = before ? 200 : 201, .body = json{{"jam", admin_json(*jam_where(database, "id", id))}}.dump()};
    }

    // The logo comes as its bytes, the browser of the admin made it small before. No logo comes as nothing and takes the old one away
    Response set_logo(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        std::string id = request.query_value("id");
        auto &database = ansekai::db::thread_connection();

        // A type a form can't send, so another site can't post one even if a cookie went along
        if (!request.header("Content-Type").starts_with("image/"))
        {
            return error_response(415, "invalid_logo");
        }

        if (!is_uuid(id) || !jam_where(database, "id", id))
        {
            return error_response(404, "unknown_jam");
        }

        if (request.body.size() > kMaxLogo)
        {
            return error_response(413, "logo_too_large");
        }

        auto type = request.body.empty() ? std::optional<std::string>("") : ansekai::site::hero::picture_type(request.body);

        if (!type)
        {
            return error_response(400, "invalid_logo");
        }

        if (type->empty())
        {
            database.query("UPDATE jams SET logo = NULL, logo_type = NULL, logo_at = NULL WHERE id = $1", {id});
        }
        else
        {
            database.query("UPDATE jams SET logo = decode($2, 'hex'), logo_type = $3, logo_at = clock_timestamp() WHERE id = $1", {id, hex_of(request.body), *type});
        }

        return {.body = json{{"jam", admin_json(*jam_where(database, "id", id))}}.dump()};
    }

    Response renew_code(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (auto refused = refuse_admin(request, body))
        {
            return *refused;
        }

        auto &database = ansekai::db::thread_connection();
        std::string id = text_field(body, "id");

        if (!is_uuid(id) || database.query("UPDATE jams SET code = $2, let_in = 0 WHERE id = $1 RETURNING 1", {id, ansekai::jams::new_code()}).empty())
        {
            return error_response(404, "unknown_jam");
        }

        return {.body = json{{"jam", admin_json(*jam_where(database, "id", id))}}.dump()};
    }

    Response remove_jam(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (auto refused = refuse_admin(request, body))
        {
            return *refused;
        }

        auto &database = ansekai::db::thread_connection();
        std::string id = text_field(body, "id");

        if (!is_uuid(id) || !jam_where(database, "id", id))
        {
            return error_response(404, "unknown_jam");
        }

        Transaction transaction(database);

        database.query("SELECT 1 FROM jams WHERE id = $1 FOR UPDATE", {id});

        if (!database.query("SELECT 1 FROM jam_members WHERE jam_id = $1 AND removed_at IS NULL LIMIT 1", {id}).empty())
        {
            return error_response(409, "has_members");
        }

        database.query("DELETE FROM jams WHERE id = $1", {id});
        transaction.commit();

        return {.body = "{}"};
    }

    Response members(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        std::string id = request.query_value("id");

        if (!is_uuid(id))
        {
            return error_response(404, "unknown_jam");
        }

        int page = std::clamp(std::atoi(request.query_value("page").c_str()), 0, kMaxSeats);
        json list = json::array();

        for (const Row &row : ansekai::db::thread_connection().query("SELECT u.id, COALESCE(u.email, ''), u.display_name, " ANSEKAI_ISO("m.joined_at") ", " ANSEKAI_ISO("m.removed_at") ", g.name "
                                                                     "FROM jam_members m JOIN users u ON u.id = m.user_id " ANSEKAI_PLACE_GAME "WHERE m.jam_id = $1 ORDER BY m.joined_at DESC, u.id LIMIT $2 OFFSET $3",
                                                                     {id, std::to_string(kPageSize + 1), std::to_string(page * kPageSize)}))
        {
            list.push_back({{"userId", *row[0]},
                            {"email", *row[1]},
                            {"name", *row[2]},
                            {"joinedAt", *row[3]},
                            {"removedAt", row[4] ? json(*row[4]) : json(nullptr)},
                            {"game", row[5] ? json(*row[5]) : json(nullptr)}});
        }

        bool more = list.size() > kPageSize;

        if (more)
        {
            list.erase(list.end() - 1);
        }

        return {.body = json{{"members", list}, {"more", more}}.dump()};
    }

    Response change_member(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (auto refused = refuse_admin(request, body))
        {
            return *refused;
        }

        std::string id = text_field(body, "id");
        std::string user = text_field(body, "userId");

        if (!is_uuid(id) || !is_uuid(user) || !body.contains("removed") || !body["removed"].is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        bool removed = body["removed"].get<bool>();

        {
            Transaction transaction(database);
            auto rows = database.query("SELECT seats > (SELECT count(*) FROM jam_members WHERE jam_id = $1 AND removed_at IS NULL AND user_id <> $2) FROM jams WHERE id = $1 FOR UPDATE", {id, user});

            if (rows.empty())
            {
                return error_response(404, "unknown_jam");
            }

            if (!removed && *rows.front()[0] != "t")
            {
                return error_response(409, "jam_full");
            }

            if (database.query("UPDATE jam_members SET removed_at = CASE WHEN $3::boolean THEN COALESCE(removed_at, now()) END WHERE jam_id = $1 AND user_id = $2 RETURNING 1", {id, user, removed ? "true" : "false"}).empty())
            {
                return error_response(404, "unknown_member");
            }

            transaction.commit();
        }

        ansekai::jams::settle(database, user);

        return {.body = "{}"};
    }
} // namespace

/**
 * What the jams of an account give it
 */
json ansekai::jams::standing_of(Database &database, const std::string &user_id, const std::string &plan)
{
    auto own = *ansekai::auth::find_plan(plan);
    json free = json::array();
    json jams = json::array();
    std::string ends_at;
    int places = 0;

    for (Standing &standing : standings(database, user_id, own))
    {
        places++;

        // A plan that has as much anyway stays what it is
        if (!standing.gives)
        {
            continue;
        }

        // All times are written the same way, so the earliest one is the smallest text
        ends_at = ends_at.empty() ? standing.ends_at : std::min(ends_at, standing.ends_at);
        jams.push_back(standing.place);

        if (standing.game.empty())
        {
            standing.place.erase("game");
            free.push_back(std::move(standing.place));
        }
    }

    return {{"places", places}, {"free", free}, {"custom", jams.empty() ? json(nullptr) : json{{"jams", jams}, {"endsAt", ends_at}, {"plan", limits_of(own)}}}};
}

/**
 * The jams a game can be for
 */
json ansekai::jams::choice_of(Database &database, const std::string &user_id, const std::string &plan, const std::string &game_id)
{
    auto own = *ansekai::auth::find_plan(plan);
    std::string game = ansekai::db::id(game_id);
    json jam = nullptr;
    json jams = json::array();

    for (Standing &standing : standings(database, user_id, own))
    {
        bool here = standing.game == game;

        if (here)
        {
            jam = standing.slug;
        }

        if (here || standing.gives)
        {
            jams.push_back(std::move(standing.place));
        }
    }

    return {{"jam", jam}, {"jams", jams}, {"planLimits", limits_of(own)}, {"planFull", own.game_limit && ansekai::games::plan_game_count(database, user_id) >= *own.game_limit}};
}

/**
 * Remember where this server and itch.io are
 */
void ansekai::jams::configure(const core::Config &given)
{
    config = &given;
    itch::configure(given.itch_url);
}

/**
 * Add the routes
 */
void ansekai::jams::add_routes(Router &router)
{
    router.add("GET", "/api/jam", [](const Request &request) { return show_public(request); }, RouteMode::Blocking);
    router.add("GET", "/api/jam/logo", [](const Request &request) { return show_logo(request); }, RouteMode::Blocking);
    router.add("GET", "/api/jams/shown", [](const Request &request) { return show_shown(request); }, RouteMode::Blocking);
    router.add("GET", "/api/jams", [](const Request &request) { return show_mine(request); }, RouteMode::Blocking);
    router.add("POST", "/api/jams/join", [](const Request &request) { return join(request); }, RouteMode::Blocking);
    router.add("POST", "/api/jams/game", [](const Request &request) { return pick(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/jams", [](const Request &request) { return list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/look", [](const Request &request) { return look(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/save", [](const Request &request) { return save(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/logo", [](const Request &request) { return set_logo(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/code", [](const Request &request) { return renew_code(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/delete", [](const Request &request) { return remove_jam(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/jams/members", [](const Request &request) { return members(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/jams/member", [](const Request &request) { return change_member(request); }, RouteMode::Blocking);
}
