#include "ansekai/game_mail/routes.hpp"

#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/content/content.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/accounts.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/letter.hpp"
#include "ansekai/game_mail/ready.hpp"
#include "ansekai/game_mail/sender.hpp"
#include "ansekai/game_mail/templates.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/spend.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <ranges>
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
constexpr ansekai::limits::Rule kReadyTests{ansekai::limits::Scope::AnyIp, 3600, 100, 0};
constexpr ansekai::limits::Rule kSaves{ansekai::limits::Scope::AnyIp, 3600, 60, 0};
constexpr ansekai::limits::Rule kDesigns{ansekai::limits::Scope::AnyIp, 60, 240, 0}; // The preview follows the typing
constexpr ansekai::limits::Rule kDrawings{ansekai::limits::Scope::AnyIp, 60, 60, 0}; // A preview with a QR code is drawn by this server
constexpr ansekai::limits::Rule kLooks{ansekai::limits::Scope::AnyIp, 60, 120, 0};
constexpr ansekai::limits::Rule kPictures{ansekai::limits::Scope::AnyIp, 60, 600, 0}; // A browser keeps each of them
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

        auto accounts = ansekai::game_mail::accounts(database, caller.game);
        auto sends = std::ranges::contains(accounts, true, &ansekai::game_mail::Account::main) ? std::nullopt : ansekai::game_mail::sending_account(database, caller.game);

        for (const auto &account : accounts)
        {
            auto or_null = [](const std::string &text) { return text.empty() ? json(nullptr) : json(text); };

            list.push_back({{"id", account.id},
                            {"address", account.address},
                            {"senderName", account.sender_name},
                            {"host", account.host},
                            {"port", account.port},
                            {"username", account.username},
                            {"perDay", account.per_day},
                            {"main", account.main || (sends && sends->id == account.id)},
                            {"tested", account.tested},
                            {"overPlan", account.over_plan},
                            {"restUntil", or_null(account.rest_until)},
                            {"lastStage", or_null(account.last_stage)},
                            {"lastCode", account.last_code == 0 ? json(nullptr) : json(account.last_code)},
                            {"lastErrorAt", or_null(account.last_error_at)},
                            {"lastSentAt", or_null(account.last_sent_at)},
                            {"sentToday", account.sent_today},
                            {"waiting", account.waiting},
                            {"kind", account.ready ? "ready" : "own"},
                            {"replyTo", account.reply_to},
                            {"textsRestUntil", or_null(account.texts_rest_until)}});
        }

        auto plan = database.query("SELECT plan FROM users WHERE id = $1", {caller.user});
        int most = plan.empty() ? 0 : ansekai::game_mail::most_accounts(*plan.front()[0]);

        // The panel may be newer than the home of a game while a network gets an update, this one knows the addresses of ours
        return {{"accounts", list}, {"most", most}, {"testTo", caller.email}, {"ready", true}};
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
            bool taken = wrong == "address_taken" || wrong == "name_taken" || wrong == "only_tests";

            return error_response(wrong == "account_not_found" ? 404 : wrong == "too_many_accounts" ? 403 : wrong == "main_away" ? 503 : taken ? 409 : 400, wrong);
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

    // An address of ours: a name before the @, who the mail is from and where answers go
    std::string save_one_of_ours(const Caller &caller, const json &body)
    {
        std::string name = text_field(body, "name");
        std::string reply_to = text_field(body, "replyTo");

        for (std::string *text : {&name, &reply_to})
        {
            std::ranges::transform(*text, text->begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
        }

        return ansekai::game_mail::save_ready(ansekai::db::thread_connection(), caller.game, {.name = name, .sender_name = text_field(body, "senderName"), .reply_to = reply_to});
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

        auto row = is_uuid(account) ? database.query("SELECT kind FROM game_mail_accounts WHERE id = $1 AND game_id = $2", {account, caller->game}) : ansekai::db::Rows{};

        if (row.empty())
        {
            return error_response(404, "account_not_found");
        }

        // One of ours reaches nobody but testers, and the main counts them. An own one connects to a machine that somebody typed in
        bool ready = *row.front()[0] == "ready";

        if (too_often(ready ? kReadyTests : kTests, ready ? "ready tests" : "tests", *caller, refusal))
        {
            return refusal;
        }

        std::string to = ready && !text_field(body, "to").empty() ? ansekai::auth::normalize_email(text_field(body, "to")) : caller->email;

        if (!ansekai::game_mail::strict_address(to))
        {
            return error_response(400, "invalid_address");
        }

        if (ready && ansekai::usage::over_limit(caller->game))
        {
            return error_response(402, "over_limit");
        }

        std::string shown = text_field(body, "templateId");

        if (!shown.empty() && (!is_uuid(shown) || database.query("SELECT 1 FROM mail_templates WHERE id = $1 AND game_id = $2", {shown, caller->game}).empty()))
        {
            return error_response(404, "template_not_found");
        }

        std::string codes = text_field(body, "codes");
        std::string language = text_field(body, "language");

        if (!codes.empty() && !std::ranges::contains(ansekai::game_mail::kCodeKinds, codes))
        {
            return error_response(400, "invalid_request");
        }

        auto id = ansekai::game_mail::add_test(database, caller->game, account, to, ansekai::content::valid_language(language) ? language : "en", shown, shown.empty() ? codes : "");

        return id ? Response{.status = 201, .body = json{{"test", std::to_string(*id)}}.dump()} : error_response(409, "test_waits");
    }

    // The words of a mail with a code in both of its languages, for the panel. The code is one nobody has
    json code_words_json(const std::string &kind, const std::string &game)
    {
        json words = json::object();

        for (const char *language : {"en", "tr"})
        {
            auto written = ansekai::game_mail::code_words(kind, game, "ABCDEFGH", std::string_view(language) == "tr");

            words[language] = written.words;
            words[language]["subject"] = written.subject;
        }

        return words;
    }

    json templates_json(const Caller &caller)
    {
        auto &database = ansekai::db::thread_connection();
        json list = json::array();
        json codes = json::array();

        for (const auto &one : ansekai::game_mail::templates(database, caller.game))
        {
            json parameters = json::array();

            for (const auto &parameter : one.content ? one.content->parameters : std::vector<ansekai::game_mail::Parameter>())
            {
                parameters.push_back(parameter.name);
            }

            list.push_back({{"id", one.id}, {"name", one.name}, {"version", one.version}, {"updatedAt", one.updated_at}, {"optedOut", one.opted_out}, {"parameters", parameters},
                            {"languages", one.content ? json(one.content->languages) : json::array()}, {"card", one.content ? ansekai::game_mail::template_card(*one.content) : json(nullptr)}});
        }

        for (std::string_view kind : ansekai::game_mail::kCodeKinds)
        {
            codes.push_back({{"kind", kind}, {"content", ansekai::game_mail::template_json(ansekai::game_mail::code_look(database, caller.game, std::string(kind)))},
                             {"words", code_words_json(std::string(kind), caller.game_name)}});
        }

        json feet = json::object();

        for (const auto &[language, foot] : ansekai::game_mail::foot_texts(caller.game_name))
        {
            feet[language] = {{"why", foot.why}, {"kind", foot.kind}, {"address", foot.address}};
        }

        auto sending = ansekai::game_mail::sending_account(database, caller.game);
        auto reach = database.query("SELECT count(*) FILTER (WHERE CASE WHEN $2 THEN email_sure_at ELSE email_verified_at END IS NOT NULL), count(*) FROM players WHERE game_id = $1 AND email IS NOT NULL",
                                    {caller.game, sending && sending->ready ? "t" : "f"});

        // The fonts say too that this server knows QR codes: while a network gets an update the panel may be newer than the home of a game
        json fonts = json::array();

        for (const auto &[name, style] : ansekai::game_mail::fonts())
        {
            fonts.push_back(name);
        }

        return {{"reach", {{"verified", std::stoll(*reach.front()[0])}, {"players", std::stoll(*reach.front()[1])}}}, {"templates", list}, {"codes", codes}, {"feet", feet}, {"fonts", fonts}};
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

    // How the mails with codes look: one kind, or all of them the same
    Response keep_codes(const Request &request)
    {
        json body;
        Response refusal;
        auto caller = designer_of(request, body, refusal);

        if (!caller || too_often(kTemplates, "templates", *caller, refusal))
        {
            return refusal;
        }

        std::vector<std::string> kinds;

        for (const json &one : body.contains("kinds") && body["kinds"].is_array() ? body["kinds"] : json::array())
        {
            std::string kind = one.is_string() ? one.get<std::string>() : "";

            if (!std::ranges::contains(ansekai::game_mail::kCodeKinds, kind) || std::ranges::contains(kinds, kind))
            {
                return error_response(400, "invalid_request");
            }

            kinds.push_back(std::move(kind));
        }

        std::string wrong = kinds.empty() ? "invalid_request" : "";
        auto design = ansekai::game_mail::read_code_design(body.contains("content") ? body["content"] : json(nullptr), wrong);

        if (design && wrong.empty())
        {
            wrong = ansekai::game_mail::save_code_look(ansekai::db::thread_connection(), caller->game, kinds, *design);
        }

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

    // A picture for the editor. It is a PNG this server took apart and put together again, and a browser takes it for nothing else
    Response show_image(const Request &request)
    {
        Response refusal;
        auto caller = caller_of(request, request.query_value("id"), refusal);

        if (!caller || too_often(kPictures, "pictures", *caller, refusal))
        {
            return refusal;
        }

        auto found = ansekai::game_mail::images(ansekai::db::thread_connection(), caller->game, {request.query_value("image")});

        if (found.empty())
        {
            return error_response(404, "image_not_found");
        }

        return {.content_type = "image/png", .body = std::move(found.begin()->second),
                .headers = {{"Cache-Control", "private, max-age=86400, immutable"}, {"X-Content-Type-Options", "nosniff"}, {"Content-Security-Policy", "default-src 'none'; sandbox"}}};
    }

    using Pictures = std::map<std::string, std::string>; // The bytes by their ids

    // The names the pictures have inside of a mail
    Pictures names_of(const Pictures &pictures)
    {
        Pictures names;

        for (const auto &[id, data] : pictures)
        {
            names.emplace(id, "cid:" + id);
        }

        return names;
    }

    // A preview has no parts beside its HTML, the pictures go into it. Only after it is written: in a mail they don't count for how long it may be. And only
    // where the writer put one: a text can say "cid:" too and would grow by a picture each time, but it has no quote of its own
    json shown(ansekai::game_mail::Written written, const Pictures &pictures)
    {
        for (const auto &[id, data] : pictures)
        {
            std::string name = "<img src=\"cid:" + id + "\"";
            std::string picture = "<img src=\"data:image/png;base64," + base64_of(data) + "\"";

            for (std::size_t at = written.html.find(name); at != std::string::npos; at = written.html.find(name, at + picture.size()))
            {
                written.html.replace(at, name.size(), picture);
            }
        }

        return {{"subject", written.subject}, {"html", written.html}, {"text", written.text}};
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

        auto &database = ansekai::db::thread_connection();
        std::string wrong;
        std::string kind = text_field(body, "codes");
        std::string language = text_field(body, "language");
        json given = body.contains("content") ? body["content"] : json(nullptr);

        // A mail with a code, before its look is saved. The words are of this server
        if (!kind.empty())
        {
            auto design = ansekai::game_mail::read_code_design(given, wrong);

            if (!design || !std::ranges::contains(ansekai::game_mail::kCodeKinds, kind))
            {
                return error_response(400, design ? "invalid_request" : wrong);
            }

            auto words = ansekai::game_mail::code_words(kind, caller->game_name, "ABCDEFGH", language == "tr");
            auto pictures = ansekai::game_mail::drawn(*design, {}, ansekai::game_mail::images(database, caller->game, ansekai::game_mail::images_of(*design)), true);

            return {.body = shown(ansekai::game_mail::write_code(*design, words.words, words.subject, language == "tr" ? "tr" : "en", names_of(pictures)), pictures).dump()};
        }

        auto content = ansekai::game_mail::read_template(given, wrong);

        if (!content)
        {
            return error_response(400, wrong);
        }

        if (std::ranges::any_of(content->rows | std::views::join, [](const auto &part) { return part.type == ansekai::game_mail::Part::Type::Qr; }) && too_often(kDrawings, "drawings", *caller, refusal))
        {
            return refusal;
        }

        auto samples = ansekai::game_mail::samples(*content);
        auto pictures = ansekai::game_mail::drawn(*content, samples, ansekai::game_mail::images(database, caller->game, ansekai::game_mail::images_of(*content)), true);
        auto main = database.query("SELECT address FROM game_mail_accounts WHERE game_id = $1 AND is_main", {caller->game});

        try
        {
            auto written = ansekai::game_mail::write_template(*content, std::ranges::contains(content->languages, language) ? language : content->language, samples,
                                                              names_of(pictures),
                                                              {.game = caller->game_name, .address = main.empty() ? "no-reply@example.com" : *main.front()[0], .link = "#"});

            return {.body = shown(std::move(written), pictures).dump()};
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
    bool changes = request.method == "POST" && (request.path == "/api/game/mail/save" || request.path == "/api/game/mail/ready" || request.path == "/api/game/mail/delete" || request.path == "/api/game/mail/main");

    std::string action = request.path == "/api/game/mail/save" || request.path == "/api/game/mail/ready" ? "saved" : request.path == "/api/game/mail/delete" ? "deleted" : "main";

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
    router.add("POST", "/api/game/mail/ready", [](const Request &request) { return change(request, save_one_of_ours); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/delete", [](const Request &request) { return change(request, delete_one); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/main", [](const Request &request) { return change(request, main_one); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/test", [](const Request &request) { return test(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/mail/templates", [](const Request &request) { return show_templates(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/mail/template", [](const Request &request) { return show_template(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/template/save", [](const Request &request) { return keep_template(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/template/delete", [](const Request &request) { return drop_template(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/codes/save", [](const Request &request) { return keep_codes(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/mail/image", [](const Request &request) { return show_image(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/image", [](const Request &request) { return keep_image(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/mail/preview", [](const Request &request) { return preview(request); }, RouteMode::Blocking);
    router.add("GET", "/api/game/mail/test", [](const Request &request) { return test_result(request); }, RouteMode::Blocking);
}
