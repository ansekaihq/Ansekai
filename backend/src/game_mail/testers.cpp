#include "ansekai/game_mail/testers.hpp"

#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/post.hpp"
#include "ansekai/game_mail/small_page.hpp"
#include "ansekai/game_mail/template.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <optional>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kMostTesters = 10;
constexpr int kInvitesADay = 10;    // Of a developer. An address gets one a day, whoever invites it
constexpr int kInviteDays = 7;
constexpr int kTestsATester = 5;
constexpr std::size_t kMaxToken = 1200;
constexpr const char *kPurpose = "mail testers";
constexpr ansekai::limits::Rule kChanges{ansekai::limits::Scope::AnyIp, 60, 30, 0};
constexpr ansekai::limits::Rule kPresses{ansekai::limits::Scope::AnyIp, 60, 30, 0};

namespace
{
    ansekai::limits::Limiter limiter;
    std::string site_url; // Set once at the start

    std::string text_in(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // The link holds the developer and the address, locked: nobody makes one for somebody else, and nothing about it lies in the database
    std::string link_for(const std::string &owner_id, const std::string &address)
    {
        std::string lock = ansekai::site::secrets::derived(kPurpose);

        return lock.empty() ? "" : site_url + "/api/mail/tester?t=" + ansekai::auth::encrypt_text(lock, owner_id + "\n" + address);
    }

    struct Invited
    {
        std::string owner;
        std::string address;
    };

    std::optional<Invited> invited_by(const std::string &token)
    {
        std::string lock = !token.empty() && token.size() <= kMaxToken ? ansekai::site::secrets::derived(kPurpose) : "";
        std::string opened = lock.empty() ? "" : ansekai::auth::decrypt_text(lock, token).value_or("");
        auto border = opened.find('\n');

        return border == std::string::npos ? std::nullopt : std::optional(Invited{opened.substr(0, border), opened.substr(border + 1)});
    }

    // An address that tells a person who knows it whose it is, and nobody else: j***@example.com
    std::string half_hidden(const std::string &address)
    {
        auto at = address.find('@');

        return at == std::string::npos || at == 0 ? "" : address.substr(0, 1) + "***" + address.substr(at);
    }

    struct Caller
    {
        std::string id;
        std::string email;
        bool held = false; // Suspended, it writes to nobody new
    };

    // Only the signed-in developer, no key and no program
    std::optional<Caller> caller_of(const Request &request, Response &refusal)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !request.header("Authorization").empty())
        {
            refusal = error_response(401, "not_signed_in");
            return std::nullopt;
        }

        if (!ansekai::game_mail::post::open())
        {
            refusal = error_response(404, "ready_off");
            return std::nullopt;
        }

        return Caller{user->id, user->email, !user->hold.empty()};
    }

    Response show(const Caller &caller, int status = 200)
    {
        return {.status = status, .body = json{{"testers", ansekai::game_mail::testers::list_json(ansekai::db::thread_connection(), caller.id, caller.email)}}.dump()};
    }

    // Invite an address, or invite it once more
    std::string invite(Database &database, const Caller &caller, const std::string &address)
    {
        if (!ansekai::game_mail::strict_address(address))
        {
            return "invalid_address";
        }

        if (address == ansekai::auth::normalize_email(caller.email))
        {
            return "own_address";
        }

        if (!ansekai::mail::enabled() || ansekai::site::secrets::derived(kPurpose).empty())
        {
            return "mail_off";
        }

        ansekai::db::Transaction transaction(database);

        // Everybody who invites the same mailbox waits here, only so it gets one a day, whatever stands behind a plus
        ansekai::db::line_up(database, "mail testers " + caller.id);
        ansekai::db::line_up(database, "mail tester " + ansekai::game_mail::testers::key_of(address));

        auto now = database.query("SELECT confirmed_at IS NOT NULL AND removed_at IS NULL FROM mail_testers WHERE owner_id = $1 AND address = $2", {caller.id, address});

        if (!now.empty() && *now.front()[0] == "t")
        {
            return "tester_known";
        }

        if (!database.query("SELECT 1 FROM ready_blocked WHERE to_key = $1 AND reason = 'invites'", {ansekai::game_mail::testers::key_of(address)}).empty())
        {
            return "tester_refuses";
        }

        auto counts = database.query("SELECT (SELECT count(*) FROM mail_testers WHERE owner_id = $1 AND removed_at IS NULL AND address <> $2), "
                                     "(SELECT count(*) FROM mail_testers WHERE owner_id = $1 AND invited_at > now() - interval '1 day'), "
                                     "EXISTS (SELECT 1 FROM mail_testers WHERE regexp_replace(address, '\\+[^@]*@', '@') = regexp_replace($2, '\\+[^@]*@', '@') AND invited_at > now() - interval '1 day')",
                                     {caller.id, address})
                          .front();

        if (std::stoi(*counts[0]) >= kMostTesters)
        {
            return "too_many_testers";
        }

        if (*counts[2] == "t")
        {
            return "invited_today";
        }

        if (std::stoi(*counts[1]) >= kInvitesADay)
        {
            return "too_many_invites";
        }

        database.query("INSERT INTO mail_testers (owner_id, address) VALUES ($1, $2) ON CONFLICT (owner_id, address) DO UPDATE SET invited_at = now(), confirmed_at = NULL, removed_at = NULL",
                       {caller.id, address});
        ansekai::mail::send(database, address, ansekai::mail::templates::kTesterInvited, {{"account", half_hidden(caller.email)}, {"link", link_for(caller.id, address)}});
        transaction.commit();

        return "";
    }

    Response add(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        Response refusal;
        auto caller = caller_of(request, refusal);

        if (!caller)
        {
            return refusal;
        }

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (auto verdict = limiter.check("mail testers " + caller->id, {.rules = {kChanges}, .allow = {}, .block = {}}, ""); verdict.status != 0)
        {
            return {.status = 429, .body = json{{"error", "too_many_requests"}, {"retryAfter", verdict.retry_after}}.dump()};
        }

        if (caller->held)
        {
            return error_response(403, "account_suspended");
        }

        std::string wrong = invite(ansekai::db::thread_connection(), *caller, ansekai::auth::normalize_email(text_in(body, "address")));

        return wrong.empty() ? show(*caller, 201) : error_response(wrong == "invalid_address" || wrong == "own_address" ? 400 : wrong == "mail_off" ? 503 : 409, wrong);
    }

    Response remove(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);
        Response refusal;
        auto caller = caller_of(request, refusal);

        if (!caller)
        {
            return refusal;
        }

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        ansekai::db::thread_connection().query("UPDATE mail_testers SET removed_at = now(), confirmed_at = NULL WHERE owner_id = $1 AND address = $2 AND removed_at IS NULL",
                                               {caller->id, ansekai::auth::normalize_email(text_in(body, "address"))});

        return show(*caller);
    }

    Response unknown(bool tr)
    {
        return ansekai::game_mail::small_page(404, tr, tr ? "Bu link çalışmıyor" : "This link doesn't work",
                                              tr ? "<h1>Bu link çalışmıyor</h1><p>Eksik kopyalanmış ya da süresi dolmuş olabilir. Seni davet eden yenisini gönderebilir.</p>"
                                                 : "<h1>This link doesn't work</h1><p>Maybe a part of it is missing, or it is too old. Whoever invited you can send a new one.</p>");
    }

    // How it stands, with what can be done about it
    Response page(Database &database, const Request &request, const std::string &token, const Invited &invited)
    {
        bool tr = ansekai::game_mail::wants_turkish(request);
        auto rows = database.query(std::format("SELECT t.confirmed_at IS NOT NULL, t.removed_at IS NOT NULL, t.invited_at > now() - interval '{} days', u.display_name, COALESCE(u.email, '') FROM mail_testers t "
                                               "JOIN users u ON u.id = t.owner_id WHERE t.owner_id = $1 AND t.address = $2",
                                               kInviteDays),
                                   {invited.owner, invited.address});
        bool closed = !database.query("SELECT 1 FROM ready_blocked WHERE to_key = $1 AND reason = 'invites'", {ansekai::game_mail::testers::key_of(invited.address)}).empty();

        if (closed)
        {
            return ansekai::game_mail::small_page(200, tr, tr ? "Artık davet almazsın" : "You get no more invitations",
                                                  tr ? "<h1>Artık davet almazsın</h1><p>Ansekai üzerinden hiçbir geliştirici bu adrese deneme maili gönderemez ve davet edemez.</p>"
                                                     : "<h1>You get no more invitations</h1><p>No developer on Ansekai can send tests to this address or invite it again.</p>");
        }

        if (rows.empty() || *rows.front()[1] == "t")
        {
            return ansekai::game_mail::small_page(200, tr, tr ? "Bu geliştiriciden deneme maili gelmiyor" : "You get no tests from this developer",
                                                  tr ? "<h1>Deneme maili gelmiyor</h1><p>Bu geliştiricinin test listesinde değilsin.</p>" : "<h1>You get no tests</h1><p>You aren't on the list of this developer.</p>");
        }

        bool confirmed = *rows.front()[0] == "t";

        if (!confirmed && *rows.front()[2] != "t")
        {
            return unknown(tr);
        }

        // The name is a text of the developer: in quotes, cleaned, and beside the address that can't be made up
        std::string name = ansekai::game_mail::html_text(ansekai::game_mail::clean_line(*rows.front()[3], 60).value_or(""));
        std::string who = (name.empty() ? "" : "\u201c" + name + "\u201d, ") + ansekai::game_mail::html_text(half_hidden(*rows.front()[4]));
        std::string title = confirmed ? (tr ? "Deneme mailleri alıyorsun" : "You get test mails") : (tr ? "Deneme maillerini almak ister misin?" : "Do you want to get test mails?");
        std::string inside = "<h1>" + title + "</h1><p>" + who + "</p>";

        if (!confirmed)
        {
            inside += ansekai::game_mail::small_form(token, tr ? "Evet, göndersin" : "Yes, send them", tr ? "Oyununun maillerini sana dener, günde en çok 5. İstediğin an durdurursun." : "Tries the mails of a game with you, at most 5 a day. Stop it whenever you like.",
                                                     "yes", tr ? "Kabul et" : "Agree", false);
        }
        else
        {
            inside += ansekai::game_mail::small_form(token, tr ? "Bu geliştirici göndermesin" : "No more from this developer", tr ? "Listesinden çıkarsın." : "You leave the list.", "stop", tr ? "Durdur" : "Stop", false);
        }

        inside += ansekai::game_mail::small_form(token, tr ? "Beni tanımıyor" : "I don't know this person", tr ? "Hiçbir geliştirici seni bir daha davet edemez." : "No developer can invite you again.", "never",
                                                 tr ? "Bir daha asla" : "Never again", true);

        return ansekai::game_mail::small_page(200, tr, title, inside);
    }

    // Opening a link changes nothing: mail servers open links too, to look behind them
    Response open_page(const Request &request)
    {
        std::string token = request.query_value("t");
        auto invited = invited_by(token);

        return invited && ansekai::site::settings()->role != "node" ? page(ansekai::db::thread_connection(), request, token, *invited) : unknown(ansekai::game_mail::wants_turkish(request));
    }

    Response press(const Request &request)
    {
        std::string token = request.query_value("t");
        auto invited = invited_by(token);

        if (!invited || ansekai::site::settings()->role == "node")
        {
            return unknown(ansekai::game_mail::wants_turkish(request));
        }

        if (limiter.check("mail tester " + invited->address, {.rules = {kPresses}, .allow = {}, .block = {}}, "").status != 0)
        {
            return error_response(429, "too_many_requests");
        }

        auto &database = ansekai::db::thread_connection();
        std::string body(request.body);
        bool one_click = body.contains("List-Unsubscribe=One-Click");

        if (body.contains("wish=yes"))
        {
            database.query(std::format("UPDATE mail_testers SET confirmed_at = COALESCE(confirmed_at, now()) WHERE owner_id = $1 AND address = $2 AND removed_at IS NULL AND invited_at > now() - interval '{} days'",
                                       kInviteDays),
                           {invited->owner, invited->address});
        }
        else if (body.contains("wish=stop") || body.contains("wish=never") || one_click)
        {
            database.query("UPDATE mail_testers SET removed_at = now(), confirmed_at = NULL WHERE address = $2 AND (owner_id = $1 OR $3::boolean) AND removed_at IS NULL",
                           {invited->owner, invited->address, body.contains("wish=never") ? "t" : "f"});

            if (body.contains("wish=never"))
            {
                database.query("INSERT INTO ready_blocked (to_key, reason) VALUES ($1, 'invites') ON CONFLICT DO NOTHING", {ansekai::game_mail::testers::key_of(invited->address)});
            }
        }

        return page(database, request, token, *invited);
    }
} // namespace

/**
 * The address of the site
 */
void ansekai::game_mail::testers::set_site(const std::string &public_url)
{
    site_url = public_url;
}

/**
 * What stands for a mailbox
 */
std::string ansekai::game_mail::testers::key_of(std::string_view address)
{
    std::string plain = auth::normalize_email(address);
    auto at = plain.find('@');
    auto plus = plain.find('+');

    if (plus != std::string::npos && plus > 0 && at != std::string::npos && plus < at)
    {
        plain.erase(plus, at - plus);
    }

    return auth::hmac_sha256_hex(site::secrets::derived("mailboxes"), plain);
}

/**
 * May this address get a test
 */
bool ansekai::game_mail::testers::may_get(Database &database, const std::string &owner_id, const std::string &owner_email, const std::string &address)
{
    std::string plain = auth::normalize_email(address);

    return !plain.empty() && (plain == auth::normalize_email(owner_email) ||
                              !database.query("SELECT 1 FROM mail_testers WHERE owner_id = $1 AND address = $2 AND confirmed_at IS NOT NULL AND removed_at IS NULL", {owner_id, plain}).empty());
}

/**
 * Where a tester stops the tests
 */
std::string ansekai::game_mail::testers::leave_link(const std::string &owner_id, const std::string &owner_email, const std::string &address)
{
    std::string plain = auth::normalize_email(address);

    return plain == auth::normalize_email(owner_email) ? "" : link_for(owner_id, plain);
}

/**
 * The testers of a developer
 */
json ansekai::game_mail::testers::list_json(Database &database, const std::string &owner_id, const std::string &owner_email)
{
    json list = json::array();
    auto left = [&database, &owner_id](const std::string &address)
    {
        auto sent = database.query("SELECT count(*) FROM ready_mails WHERE owner_id = $1 AND kind = 'test' AND to_key = $2 AND state IN ('sending', 'sent', 'unsure') AND sending_at > now() - interval '1 day'",
                                   {owner_id, key_of(address)});

        return std::max(0, kTestsATester - std::stoi(*sent.front()[0]));
    };

    // The own address was proven when the account was made
    if (std::string own = auth::normalize_email(owner_email); !own.empty())
    {
        list.push_back({{"address", own}, {"own", true}, {"state", "confirmed"}, {"left", left(own)}});
    }

    for (const auto &row : database.query(std::format("SELECT address, confirmed_at IS NOT NULL, invited_at > now() - interval '{} days', invited_at <= now() - interval '1 day' FROM mail_testers "
                                                      "WHERE owner_id = $1 AND removed_at IS NULL ORDER BY confirmed_at IS NULL, address",
                                                      kInviteDays),
                                          {owner_id}))
    {
        bool confirmed = *row[1] == "t";

        list.push_back({{"address", *row[0]}, {"own", false}, {"state", confirmed ? "confirmed" : *row[2] == "t" ? "invited" : "late"}, {"left", confirmed ? left(*row[0]) : 0}, {"again", !confirmed && *row[3] == "t"}});
    }

    return list;
}

/**
 * Add the routes
 */
void ansekai::game_mail::testers::add_routes(Router &router)
{
    router.add("POST", "/api/mail/testers", [](const Request &request) { return add(request); }, RouteMode::Blocking);
    router.add("POST", "/api/mail/testers/remove", [](const Request &request) { return remove(request); }, RouteMode::Blocking);
    router.add("GET", "/api/mail/tester", [](const Request &request) { return open_page(request); }, RouteMode::Blocking);
    router.add("POST", "/api/mail/tester", [](const Request &request) { return press(request); }, RouteMode::Blocking);
}
