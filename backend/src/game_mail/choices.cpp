#include "ansekai/game_mail/choices.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/game_mail/template.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <format>
#include <optional>
#include <stdexcept>
#include <utility>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Choice;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;

/**
 * Constants
 */
constexpr std::size_t kKeyBytes = 32;
constexpr std::size_t kMaxToken = 400;
constexpr const char *kSample = "sample";
constexpr ansekai::limits::Rule kPresses{ansekai::limits::Scope::AnyIp, 60, 30, 0};

namespace
{
    ansekai::limits::Limiter limiter;
    std::string site_url; // Set once at the start

    // Every row that says no to an address or to a template, by itself, by its name or by one that had the name before. $2 is the address, $3 the name, $4 the id
    constexpr const char *kSaidNo = "((kind = 'address' AND value = $2) OR (kind = 'template' AND (value = $3 OR template_id = $4 OR template_id IN "
                                     "(SELECT n.template_id FROM mail_template_names n WHERE n.game_id = mail_refusals.game_id AND n.name = $3))))";

    std::string link_with(const std::string &key)
    {
        std::string lock = ansekai::site::secrets::derived("mail choices");

        if (lock.empty())
        {
            throw std::runtime_error("this server has no key file, no link can be made");
        }

        // The name of a main may be one that only game clients reach, players of its games find the site under its own address
        auto settings = ansekai::site::settings();

        return (settings->role == "node" || site_url.empty() ? ansekai::network::url_of(settings->node_name) : site_url) + "/api/mail/choices?t=" + ansekai::auth::encrypt_text(lock, key);
    }

    // The key in a link, empty for one this server didn't lock. Whoever tries links out ends here, before anything asks the database
    std::string key_in(const std::string &token)
    {
        std::string lock = token.size() <= kMaxToken ? ansekai::site::secrets::derived("mail choices") : "";

        return lock.empty() ? "" : ansekai::auth::decrypt_text(lock, token).value_or("");
    }

    // What a link is about now, and the player who has that mailbox today: empty when nobody in the game has it
    std::optional<Choice> choice_of(Database &database, const std::string &key)
    {
        auto rows = key.empty() ? ansekai::db::Rows{}
                                : database.query("SELECT l.game_id, COALESCE(p.id::text, ''), l.email, l.template_id, COALESCE(t.name, l.template_name), l.address FROM mail_links l "
                                                 "LEFT JOIN players p ON p.game_id = l.game_id AND p.email = l.email LEFT JOIN mail_templates t ON t.id = l.template_id AND t.game_id = l.game_id "
                                                 "WHERE l.key = $1",
                                                 {key});

        return rows.empty() ? std::nullopt
                            : std::optional(Choice{*rows.front()[0], *rows.front()[1], *rows.front()[2], *rows.front()[3], *rows.front()[4], *rows.front()[5]});
    }

    Response page_response(int status, std::string body)
    {
        return {.status = status,
                .content_type = "text/html; charset=utf-8",
                .body = std::move(body),
                .headers = {{"Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'"},
                            {"X-Content-Type-Options", "nosniff"},
                            {"Referrer-Policy", "same-origin"},
                            {"X-Robots-Tag", "noindex"},
                            {"Cache-Control", "no-store"}}};
    }

    std::string page(bool tr, std::string_view title, std::string_view inside)
    {
        return std::format("<!doctype html><html lang=\"{}\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>{}</title><style>"
                           "body{{margin:0;min-height:100vh;display:grid;place-items:center;background:#f6f3ee;color:#17151f;font:16px/1.5 -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Arial,sans-serif}}"
                           "main{{box-sizing:border-box;width:100%;max-width:520px;padding:20px}}h1{{margin:0 0 6px;font-size:26px;line-height:1.2}}p{{margin:0;color:#5d5966}}"
                           "form{{display:flex;gap:16px;align-items:center;justify-content:space-between;margin:14px 0 0;padding:18px 20px;border-radius:20px;background:#fff}}"
                           "form div{{min-width:0;overflow-wrap:anywhere}}b{{display:block}}small{{color:#5d5966;font-size:14px}}"
                           "button{{flex:none;min-height:44px;padding:0 20px;border:0;border-radius:999px;background:#17151f;color:#fff;font:inherit;font-weight:600;cursor:pointer}}"
                           "button.back{{background:#ece7de;color:#17151f}}button:focus-visible{{outline:3px solid #5b4bff;outline-offset:2px}}.note{{margin:16px 4px 0;font-size:14px}}"
                           "</style></head><body><main>{}</main></body></html>",
                           tr ? "tr" : "en", ansekai::game_mail::html_text(title), inside);
    }

    bool in_turkish(const Request &request)
    {
        return request.header("Accept-Language").starts_with("tr");
    }

    Response unknown(bool tr)
    {
        return page_response(404, page(tr, tr ? "Bu link çalışmıyor" : "This link doesn't work",
                                       tr ? "<h1>Bu link çalışmıyor</h1><p>Eksik kopyalanmış olabilir. Maildeki linki yeniden aç.</p>"
                                          : "<h1>This link doesn't work</h1><p>Maybe a part of it is missing. Open it from the mail again.</p>"));
    }

    // One of the two choices with its button. The state is in words too, not only in a color
    std::string row(bool tr, std::string_view token, const Choice &choice, bool address, bool off)
    {
        std::string name = address ? (tr ? "Bu adresten gelen mailler" : "Mails from this address") : (tr ? "Bu tipteki mailler" : "Mails of this kind");
        std::string state = off ? (tr ? "Kapalı, artık gelmiyor" : "Off, you get no more") : (tr ? "Açık" : "On");
        std::string label = off ? (tr ? "Geri aç" : "Turn on again") : (tr ? "İstemiyorum" : "Stop these");

        return std::format("<form method=\"post\" action=\"?t={}\"><input type=\"hidden\" name=\"what\" value=\"{}\"><div><b>{}</b><small>{}<br>{}</small></div>"
                           "<button name=\"wish\" value=\"{}\"{}>{}</button></form>",
                           token, address ? "address" : "template", name, ansekai::game_mail::html_text(address ? choice.address : choice.template_name), state, off ? "allow" : "stop",
                           off ? " class=\"back\"" : "", label);
    }

    Response sample(bool tr)
    {
        return page_response(200, page(tr, tr ? "Bu bir deneme maili" : "This was a test mail",
                                       tr ? "<h1>Bu bir deneme maili</h1><p>Oyunculara giden maillerde bu link, artık istemedikleri mailleri kapattıkları sayfayı açar.</p>"
                                          : "<h1>This was a test mail</h1><p>In the mails to players this link opens the page where they turn off mails they don't want.</p>"));
    }

    Response show(Database &database, const Request &request, const std::string &token, const Choice &choice, bool address_first)
    {
        bool tr = in_turkish(request);
        auto games = database.query("SELECT name FROM games WHERE id = $1 AND deleted_at IS NULL", {choice.game});

        // The mailbox has no account there any more, so nothing comes to it
        if (!games.empty() && choice.player.empty())
        {
            return page_response(200, page(tr, tr ? "Bu adrese mail gelmiyor" : "This address gets no mails",
                                           tr ? "<h1>Bu adrese mail gelmiyor</h1><p>Oyunda bu mail adresiyle bir hesap yok.</p>"
                                              : "<h1>This address gets no mails</h1><p>No account of the game has this email.</p>"));
        }

        if (games.empty())
        {
            return page_response(200, page(tr, tr ? "Bu oyun artık yok" : "This game is gone",
                                           tr ? "<h1>Bu oyun artık yok</h1><p>Sana mail de göndermiyor.</p>" : "<h1>This game is gone</h1><p>It sends you no mails either.</p>"));
        }

        bool address = false;
        bool kind = false;

        for (const auto &row : database.query(std::format("SELECT kind FROM mail_refusals WHERE player_id = $1 AND {}", kSaidNo), {choice.player, choice.address, choice.template_name, choice.template_id}))
        {
            (*row[0] == "address" ? address : kind) = true;
        }

        std::string game = ansekai::game_mail::html_text(*games.front()[0]);
        std::string title = tr ? "Hangi mailleri istiyorsun?" : "Which mails do you want?";
        std::string first = row(tr, token, choice, address_first, address_first ? address : kind);
        std::string second = row(tr, token, choice, !address_first, address_first ? kind : address);
        std::string note = tr ? "Şifren ve mail adresin için istediğin kodlar her zaman gelir." : "The codes you ask for, for your password and your email, always come.";

        return page_response(200, page(tr, title, "<h1>" + title + "</h1><p>" + game + "</p>" + first + second + "<p class=\"note\">" + note + "</p>"));
    }

    Response open_page(const Request &request)
    {
        std::string token = request.query_value("t");
        std::string key = key_in(token);

        if (key == kSample)
        {
            return sample(in_turkish(request));
        }

        auto &database = ansekai::db::thread_connection();
        auto choice = choice_of(database, key);

        return choice ? show(database, request, token, *choice, request.query_value("c") == "address") : unknown(in_turkish(request));
    }

    Response press(const Request &request)
    {
        std::string token = request.query_value("t");
        std::string key = key_in(token);

        if (key == kSample)
        {
            return sample(in_turkish(request));
        }

        // Counted by the key: only who has the mail comes this far
        if (!key.empty() && limiter.check("mail choices " + key, {.rules = {kPresses}, .allow = {}, .block = {}}, "").status != 0)
        {
            return ansekai::http::error_response(429, "too_many_requests");
        }

        // The button a mail app shows beside the sender presses this one without a page, it speaks of the sender
        bool from_app = request.body.contains("One-Click") && request.body.contains("List-Unsubscribe");
        Request form;
        form.query = request.body;
        std::string what = from_app ? "address" : form.query_value("what");
        std::string wish = from_app ? "stop" : form.query_value("wish");

        if ((what != "address" && what != "template") || (wish != "stop" && wish != "allow"))
        {
            return unknown(in_turkish(request));
        }

        auto &database = ansekai::db::thread_connection();
        auto choice = choice_of(database, key);

        if (!choice)
        {
            return unknown(in_turkish(request));
        }

        if (choice->player.empty())
        {
            return show(database, request, token, *choice, what == "address");
        }

        const std::string &value = what == "address" ? choice->address : choice->template_name;

        if (wish == "allow")
        {
            ansekai::db::Transaction transaction(database);

            // A no to another template that had this name when it was said and is still there stays, under the name that one has now
            database.query("WITH others AS (DELETE FROM mail_refusals r USING mail_templates t WHERE r.player_id = $1 AND r.kind = 'template' AND r.value = $2 AND $4 = 'template' "
                           "AND t.id = r.template_id AND t.id <> $3 AND t.name <> r.value RETURNING r.player_id, r.game_id, r.kind, t.name, r.template_id) "
                           "INSERT INTO mail_refusals (player_id, game_id, kind, value, template_id) SELECT * FROM others ON CONFLICT DO NOTHING",
                           {choice->player, choice->template_name, choice->template_id, what});
            database.query(std::format("DELETE FROM mail_refusals WHERE player_id = $1 AND {} AND kind = $5 "
                                       "AND NOT EXISTS (SELECT 1 FROM mail_templates t WHERE t.id = mail_refusals.template_id AND t.id <> $4)",
                                       kSaidNo),
                           {choice->player, choice->address, choice->template_name, choice->template_id, what});
            transaction.commit();
        }
        else
        {
            // A player that is gone gets no mails, there is nothing to keep then
            database.query("INSERT INTO mail_refusals (player_id, game_id, kind, value, template_id) SELECT p.id, p.game_id, $3, $4, CASE WHEN $3 = 'template' THEN $5::uuid "
                           "ELSE '00000000-0000-0000-0000-000000000000' END FROM players p WHERE p.id = $1 AND p.game_id = $2 ON CONFLICT DO NOTHING",
                           {choice->player, choice->game, what, value, choice->template_id});
        }

        return show(database, request, token, *choice, what == "address");
    }
} // namespace

/**
 * The link to a choice
 */
std::string ansekai::game_mail::choice_link(Database &database, const Choice &choice)
{
    // One key for every mail of a kind to a mailbox: the link of an old mail works as long as the newest one
    auto rows = database.query("INSERT INTO mail_links (key, game_id, player_id, email, template_id, template_name, address) VALUES ($1, $2, $3, $4, $5, $6, $7) "
                               "ON CONFLICT (player_id, email, template_id, address) DO UPDATE SET sent_at = now(), template_name = $6 RETURNING key",
                               {auth::random_token(kKeyBytes), choice.game, choice.player, choice.email, choice.template_id, choice.template_name, choice.address});

    return link_with(*rows.front()[0]);
}

/**
 * The link of a test
 */
std::string ansekai::game_mail::sample_link()
{
    return link_with(kSample);
}

/**
 * Did the player say no
 */
bool ansekai::game_mail::refused(Database &database, const std::string &player_id, const std::string &template_id, const std::string &template_name, const std::string &address)
{
    return !database.query(std::format("SELECT 1 FROM mail_refusals WHERE player_id = $1 AND {} LIMIT 1", kSaidNo), {player_id, address, template_name, template_id}).empty();
}

/**
 * Set the address of the site
 */
void ansekai::game_mail::set_site(const std::string &public_url)
{
    site_url = public_url.ends_with('/') ? public_url.substr(0, public_url.size() - 1) : public_url;
}

/**
 * Add the page of the choices
 */
void ansekai::game_mail::add_choice_routes(Router &router)
{
    router.add("GET", "/api/mail/choices", [](const Request &request) { return open_page(request); }, RouteMode::Blocking);
    router.add("POST", "/api/mail/choices", [](const Request &request) { return press(request); }, RouteMode::Blocking);
}
