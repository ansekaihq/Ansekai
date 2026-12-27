#include "ansekai/game_mail/routes.hpp"

#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/accounts.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/letter.hpp"
#include "ansekai/game_mail/sender.hpp"
#include "ansekai/game_mail/templates.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <string>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::game_mail::AccountForm;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
// A test connects to a machine that somebody typed in: enough to get a login right, too few to look around with
constexpr ansekai::limits::Rule kTests{ansekai::limits::Scope::AnyIp, 3600, 10, 0};
constexpr ansekai::limits::Rule kSaves{ansekai::limits::Scope::AnyIp, 3600, 60, 0};
constexpr ansekai::limits::Rule kDesigns{ansekai::limits::Scope::AnyIp, 60, 240, 0}; // The preview follows the typing
constexpr ansekai::limits::Rule kLooks{ansekai::limits::Scope::AnyIp, 60, 120, 0};
constexpr ansekai::limits::Rule kTemplates{ansekai::limits::Scope::AnyIp, 600, 120, 0}; // Each is a new version
constexpr ansekai::limits::Rule kTells{ansekai::limits::Scope::AnyIp, 600, 3, 0}; // The first mail says enough, whoever saves ten times gets no ten mails

namespace
{
    ansekai::limits::Limiter limiter;

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    int number_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_number_integer() && field->get<int64_t>() > 0 && field->get<int64_t>() <= 1000000000 ? field->get<int>() : 0;
    }

    // Who asks and for which game. Only the signed-in owner: no deploy key and no program gets here, on a node the ticket of the main says who it was
    struct Caller
    {
        std::string user;
        std::string email;
        std::string game;
        std::string game_name;
    };

    std::optional<Caller> caller_of(const Request &request, const std::string &game_id, Response &refusal)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        auto user = ansekai::auth::request_user(request);

        if (!user || (ansekai::site::settings()->role == "node" ? !ticket || !ticket->person : !request.header("Authorization").empty()))
        {
            refusal = error_response(401, "not_signed_in");
            return std::nullopt;
        }

        auto game = is_uuid(game_id) ? ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id) : std::nullopt;

        if (!game)
        {
            refusal = error_response(404, "game_not_found");
            return std::nullopt;
        }

        return Caller{user->id, user->email, game_id, game->name};
    }

    bool too_often(const ansekai::limits::Rule &rule, const char *what, const Caller &caller, Response &refusal)
    {
        auto verdict = limiter.check(std::string("game mail ") + what + " " + caller.user, {.rules = {rule}, .allow = {}, .block = {}}, "");

        if (verdict.status == 0)
        {
            return false;
        }

        refusal = {.status = 429, .body = json{{"error", "too_many_requests"}, {"retryAfter", verdict.retry_after}}.dump()};

        return true;
    }

    json accounts_json(const Caller &caller)
    {
        auto &database = ansekai::db::thread_connection();
        json list = json::array();

        for (const auto &account : ansekai::game_mail::accounts(database, caller.game))
        {
            auto or_null = [](const std::string &text) { return text.empty() ? json(nullptr) : json(text); };

            list.push_back({{"id", account.id},
                            {"address", account.address},
                            {"senderName", account.sender_name},
                            {"host", account.host},
                            {"port", account.port},
                            {"username", account.username},
                            {"perDay", account.per_day},
                            {"main", account.main},
                            {"tested", account.tested},
                            {"overPlan", account.over_plan},
                            {"restUntil", or_null(account.rest_until)},
                            {"lastStage", or_null(account.last_stage)},
                            {"lastCode", account.last_code == 0 ? json(nullptr) : json(account.last_code)},
                            {"lastErrorAt", or_null(account.last_error_at)},
                            {"lastSentAt", or_null(account.last_sent_at)},
                            {"sentToday", account.sent_today},
                            {"waiting", account.waiting}});
        }

        auto plan = database.query("SELECT plan FROM users WHERE id = $1", {caller.user});
        int most = plan.empty() ? 0 : ansekai::game_mail::most_accounts(*plan.front()[0]);

        return {{"accounts", list}, {"most", most}, {"testTo", caller.email}};
    }

    Response show(const Request &request)
    {
        Response refusal;
        auto caller = caller_of(request, request.query_value("id"), refusal);

        return caller ? Response{.body = accounts_json(*caller).dump()} : refusal;
    }

    // Each of the changes: read the body, know the caller, change, show how it is now
    template <typename Change> Response change(const Request &request, Change change)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        Response refusal;
        auto caller = caller_of(request, text_field(body, "gameId"), refusal);

        if (!caller || too_often(kSaves, "saves", *caller, refusal))
        {
            return refusal;
        }

        std::string wrong = change(*caller, body);

        if (!wrong.empty())
        {
            return error_response(wrong == "account_not_found" ? 404 : wrong == "too_many_accounts" ? 403 : wrong == "address_taken" ? 409 : 400, wrong);
        }

        // On another server the main does it, only that one has the mails of the site
        if (ansekai::site::settings()->role != "node")
        {
            ansekai::game_mail::tell_owner(request, caller->user, caller->game, 200);
        }

        return {.body = accounts_json(*caller).dump()};
    }

    std::string save(const Caller &caller, const json &body)
    {
        AccountForm form{.id = text_field(body, "accountId"), .address = text_field(body, "address"), .sender_name = text_field(body, "senderName"),
                         .host = text_field(body, "host"), .port = number_field(body, "port"), .username = text_field(body, "username"), .password = text_field(body, "password"),
                         .per_day = number_field(body, "perDay")};

        return !form.id.empty() && !is_uuid(form.id) ? "account_not_found" : ansekai::game_mail::save_account(ansekai::db::thread_connection(), caller.game, form);
    }

    std::string delete_one(const Caller &caller, const json &body)
    {
        std::string id = text_field(body, "accountId");

        return is_uuid(id) && ansekai::game_mail::delete_account(ansekai::db::thread_connection(), caller.game, id) ? "" : "account_not_found";
    }

    std::string main_one(const Caller &caller, const json &body)
    {
        std::string id = text_field(body, "accountId");

        return is_uuid(id) ? ansekai::game_mail::make_main(ansekai::db::thread_connection(), caller.game, id) : "account_not_found";
    }

    // Puts a mail in line and answers at once: a request that waited for the mail server of a stranger would hold a thread of this server as long as that likes
    Response test(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        Response refusal;
        auto caller = caller_of(request, text_field(body, "gameId"), refusal);
        std::string account = text_field(body, "accountId");

        if (!caller)
        {
            return refusal;
        }

        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(account) || database.query("SELECT 1 FROM game_mail_accounts WHERE id = $1 AND game_id = $2", {account, caller->game}).empty())
        {
            return error_response(404, "account_not_found");
        }

        if (too_often(kTests, "tests", *caller, refusal))
        {
            return refusal;
        }

        std::string shown = text_field(body, "templateId");

        if (!shown.empty() && (!is_uuid(shown) || database.query("SELECT 1 FROM mail_templates WHERE id = $1 AND game_id = $2", {shown, caller->game}).empty()))
        {
            return error_response(404, "template_not_found");
        }

        auto id = ansekai::game_mail::add_test(database, caller->game, account, caller->email, text_field(body, "language") == "tr", shown);

        return id ? Response{.status = 201, .body = json{{"test", std::to_string(*id)}}.dump()} : error_response(409, "test_waits");
    }

    json templates_json(const Caller &caller)
    {
        auto &database = ansekai::db::thread_connection();
        json list = json::array();

        for (const auto &one : ansekai::game_mail::templates(database, caller.game))
        {
            list.push_back({{"id", one.id}, {"name", one.name}, {"version", one.version}, {"updatedAt", one.updated_at}, {"optedOut", one.opted_out}, {"subject", one.subject}, {"accent", one.accent},
                            {"parameters", one.parameters}});
        }

        auto look = ansekai::game_mail::look(database, caller.game);
        auto reach = database.query("SELECT count(*) FILTER (WHERE email_verified_at IS NOT NULL), count(*) FROM players WHERE game_id = $1 AND email IS NOT NULL", {caller.game});

        return {{"reach", {{"verified", std::stoll(*reach.front()[0])}, {"players", std::stoll(*reach.front()[1])}}},
                {"templates", list}, {"look", {{"accent", look.accent}, {"logo", look.logo.empty() ? json(nullptr) : json(look.logo)}}}};
    }

    Response show_templates(const Request &request)
    {
        Response refusal;
        auto caller = caller_of(request, request.query_value("id"), refusal);

        return caller && !too_often(kLooks, "looks", *caller, refusal) ? Response{.body = templates_json(*caller).dump()} : refusal;
    }

    Response template_answer(const Caller &caller, const std::string &id)
    {
        auto stored = is_uuid(id) ? ansekai::game_mail::template_by_id(ansekai::db::thread_connection(), caller.game, id) : std::nullopt;

        return stored ? Response{.body = json{{"template", {{"id", stored->id}, {"name", stored->name}, {"version", stored->version}, {"content", ansekai::game_mail::template_json(stored->content)}}}}.dump()}
                      : error_response(404, "template_not_found");
    }

    Response show_template(const Request &request)
    {
        Response refusal;
        auto caller = caller_of(request, request.query_value("id"), refusal);

        return caller && !too_often(kLooks, "looks", *caller, refusal) ? template_answer(*caller, request.query_value("template")) : refusal;
    }

    // What a request of the designer needs before it does anything: a JSON body, the owner, and not too many of them
    std::optional<Caller> designer_of(const Request &request, json &body, Response &refusal)
    {
        body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            refusal = error_response(400, "invalid_request");
            return std::nullopt;
        }

        auto caller = caller_of(request, text_field(body, "gameId"), refusal);

        return caller && !too_often(kDesigns, "designs", *caller, refusal) ? caller : std::nullopt;
    }

    Response keep_template(const Request &request)
    {
        json body;
        Response refusal;
        auto caller = designer_of(request, body, refusal);

        if (!caller || too_often(kTemplates, "templates", *caller, refusal))
        {
            return refusal;
        }

        std::string id = text_field(body, "templateId");
        std::string wrong;
        auto content = ansekai::game_mail::read_template(body.contains("content") ? body["content"] : json(nullptr), wrong);

        if (content)
        {
            wrong = !id.empty() && !is_uuid(id) ? "template_not_found" : ansekai::game_mail::save_template(ansekai::db::thread_connection(), caller->game, id, text_field(body, "name"), *content);
        }

        if (!wrong.empty())
        {
            return error_response(wrong == "template_not_found" ? 404 : wrong == "too_many_templates" ? 403 : wrong == "name_taken" ? 409 : 400, wrong);
        }

        return template_answer(*caller, id);
    }

    Response drop_template(const Request &request)
    {
        json body;
        Response refusal;
        auto caller = designer_of(request, body, refusal);
        std::string id = text_field(body.is_object() ? body : json::object(), "templateId");

        if (!caller)
        {
            return refusal;
        }

        return is_uuid(id) && ansekai::game_mail::delete_template(ansekai::db::thread_connection(), caller->game, id) ? Response{.body = templates_json(*caller).dump()}
                                                                                                                       : error_response(404, "template_not_found");
    }

    Response keep_look(const Request &request)
    {
        json body;
        Response refusal;
        auto caller = designer_of(request, body, refusal);

        if (!caller)
        {
            return refusal;
        }

        std::string wrong = ansekai::game_mail::save_look(ansekai::db::thread_connection(), caller->game, {.accent = text_field(body, "accent"), .logo = text_field(body, "logo")});

        return wrong.empty() ? Response{.body = templates_json(*caller).dump()} : error_response(400, wrong);
    }

    std::string base64_of(const std::string &data)
    {
        std::string encoded(4 * ((data.size() + 2) / 3) + 1, '\0');

        encoded.resize(static_cast<std::size_t>(EVP_EncodeBlock(reinterpret_cast<unsigned char *>(encoded.data()), reinterpret_cast<const unsigned char *>(data.data()), static_cast<int>(data.size()))));

        return encoded;
    }

    Response keep_image(const Request &request)
    {
        json body;
        Response refusal;
        auto caller = designer_of(request, body, refusal);

        if (!caller)
        {
            return refusal;
        }

        std::string text = text_field(body, "data");
        std::string data(text.size() / 4 * 3 + 3, '\0');
        int size = text.empty() || text.size() % 4 != 0 ? -1 : EVP_DecodeBlock(reinterpret_cast<unsigned char *>(data.data()), reinterpret_cast<const unsigned char *>(text.data()), static_cast<int>(text.size()));

        if (size < 0)
        {
            return error_response(400, "invalid_image");
        }

        // The zeros its padding stands for are behind the end of the picture, they fall away there
        data.resize(static_cast<std::size_t>(size));

        std::string wrong;
        std::string id = ansekai::game_mail::add_image(ansekai::db::thread_connection(), caller->game, data, wrong);

        return id.empty() ? error_response(wrong == "too_many_images" ? 403 : 400, wrong) : Response{.status = 201, .body = json{{"image", id}}.dump()};
    }

    // The mail as a player gets it, made by the same code. The panel shows it in a frame that runs nothing
    Response preview(const Request &request)
    {
        json body;
        Response refusal;
        auto caller = designer_of(request, body, refusal);

        if (!caller)
        {
            return refusal;
        }

        // How the mails with codes look, before it is saved. The words are of this server
        if (body.contains("look") && body["look"].is_object())
        {
            std::string logo = text_field(body["look"], "logo");
            auto letter = ansekai::game_mail::code_letter("reset", "no-reply@example.com", "", caller->email, caller->game_name, "ABCDEFGH", text_field(body, "language") == "tr", text_field(body["look"], "accent"));
            auto found = ansekai::game_mail::images(ansekai::db::thread_connection(), caller->game, logo.empty() ? std::vector<std::string>{} : std::vector{logo});

            if (!found.empty())
            {
                letter = ansekai::game_mail::code_letter("reset", "no-reply@example.com", "", caller->email, caller->game_name, "ABCDEFGH", text_field(body, "language") == "tr",
                                                         text_field(body["look"], "accent"), "logo");
                letter.html.replace(letter.html.find("cid:logo"), 8, "data:image/png;base64," + base64_of(found.begin()->second));
            }

            return {.body = json{{"subject", letter.subject}, {"html", letter.html}, {"text", letter.text}}.dump()};
        }

        std::string wrong;
        auto content = ansekai::game_mail::read_template(body.contains("content") ? body["content"] : json(nullptr), wrong);

        if (!content)
        {
            return error_response(400, wrong);
        }

        auto &database = ansekai::db::thread_connection();
        auto main = database.query("SELECT address FROM game_mail_accounts WHERE game_id = $1 AND is_main", {caller->game});
        std::map<std::string, std::string> pictures;

        for (const auto &[id, data] : ansekai::game_mail::images(database, caller->game, ansekai::game_mail::images_of(*content)))
        {
            pictures.emplace(id, "data:image/png;base64," + base64_of(data));
        }

        try
        {
            auto written = ansekai::game_mail::write_template(*content, ansekai::game_mail::samples(*content), pictures,
                                                              {.game = caller->game_name, .address = main.empty() ? "no-reply@example.com" : *main.front()[0], .link = "#"});

            return {.body = json{{"subject", written.subject}, {"html", written.html}, {"text", written.text}}.dump()};
        }
        catch (const ansekai::game_mail::TooLarge &)
        {
            return error_response(400, "mail_too_large");
        }
    }

    Response test_result(const Request &request)
    {
        Response refusal;
        auto caller = caller_of(request, request.query_value("id"), refusal);

        if (!caller)
        {
            return refusal;
        }

        std::string text = request.query_value("test");
        int64_t id = 0;
        auto read = std::from_chars(text.data(), text.data() + text.size(), id);
        auto state = read.ec == std::errc() && read.ptr == text.data() + text.size() && id > 0 ? ansekai::game_mail::test_state(ansekai::db::thread_connection(), caller->game, id) : std::nullopt;

        if (!state)
        {
            return error_response(404, "test_not_found");
        }

        return {.body = json{{"state", state->state}, {"stage", state->stage}, {"code", state->code == 0 ? json(nullptr) : json(state->code)}}.dump()};
    }
} // namespace

/**
 * Tell the owner about a change
 */
void ansekai::game_mail::tell_owner(const Request &request, const std::string &user_id, const std::string &game_id, int status)
{
    bool changes = request.method == "POST" && (request.path == "/api/game/mail/save" || request.path == "/api/game/mail/delete" || request.path == "/api/game/mail/main");

    std::string action = request.path == "/api/game/mail/save" ? "saved" : request.path == "/api/game/mail/delete" ? "deleted" : "main";

    // Each kind of change has its own count, and only what says something is counted: nobody fills it up with one to hide another
    if (!changes || (status >= 400 && status < 500) || limiter.check("game mail tells " + action + " " + game_id, {.rules = {kTells}, .allow = {}, .block = {}}, "").status != 0)
    {
        return;
    }

    auto &database = db::thread_connection();
    auto rows = database.query("SELECT name FROM games WHERE id = $1", {game_id});
    json body = core::parse_json(request.body);
    std::string address = body.is_object() ? text_field(body, "address") : "";

    // What the request says stands in a mail of this site. Only a save names the address, and only one that is an address goes in
    std::ranges::transform(address, address.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
    address = action == "saved" && strict_address(address) ? address : "";

    mail::send_to_user(database, user_id, mail::templates::kSecurityChanged,
                       {{"change", "mail_account"}, {"action", action}, {"address", address}, {"game", rows.empty() ? "" : *rows.front()[0]}});
}

/**
 * Add the routes of the mail page
 */
void ansekai::game_mail::add_routes(Router &router)
{
    router.add("GET", "/api/game/mail", [](const Request &request) { return show(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/save", [](const Request &request) { return change(request, save); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/delete", [](const Request &request) { return change(request, delete_one); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/main", [](const Request &request) { return change(request, main_one); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/test", [](const Request &request) { return test(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/mail/templates", [](const Request &request) { return show_templates(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/mail/template", [](const Request &request) { return show_template(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/template/save", [](const Request &request) { return keep_template(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/template/delete", [](const Request &request) { return drop_template(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/look", [](const Request &request) { return keep_look(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/image", [](const Request &request) { return keep_image(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/preview", [](const Request &request) { return preview(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/mail/test", [](const Request &request) { return test_result(request); }, RouteMode::Blocking);
}
