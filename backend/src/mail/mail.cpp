#include "anteiku/mail/mail.hpp"

#include "anteiku/auth/crypto.hpp"
#include "anteiku/site/site.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <condition_variable>
#include <ctime>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

/**
 * Usings
 */
using anteiku::db::Database;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::chrono::seconds kRound(3);
constexpr int kBatch = 20;
constexpr long kTimeoutSeconds = 20;
constexpr int kMaxDelayMinutes = 180;
constexpr const char *kGiveUpAfter = "1 day";
constexpr const char *kKeepSentFor = "30 days";

namespace
{
    std::mutex mutex;
    std::optional<anteiku::core::Config> server; // Only the mail fields count

    // How a mail looks: its color, the character on top and what it says
    struct Tone
    {
        const char *band;   // The soft color behind the title
        const char *accent; // The color of the small word above the title
    };

    constexpr Tone kHappy = {"#e9e5ff", "#5b4bff"};
    constexpr Tone kGood = {"#dcf2e5", "#1f7a4a"};
    constexpr Tone kCareful = {"#fbefd2", "#94650c"};
    constexpr Tone kSad = {"#f9e1e1", "#a83434"};

    struct Content
    {
        std::string subject;
        Tone tone = kHappy;
        std::string character; // A file in /mail of the site, a character of Anteiku
        std::string kicker;    // A short word above the title
        std::string title;
        std::vector<std::string> lines;
        std::vector<std::pair<std::string, std::string>> facts; // Shown in a box, like the time and the address of a sign in
        std::string button;
        std::string link;
        std::string note; // Smaller, under the button
    };

    std::string escape(const std::string &text)
    {
        std::string escaped;

        for (char letter : text)
        {
            switch (letter)
            {
            case '&':
                escaped += "&amp;";
                break;
            case '<':
                escaped += "&lt;";
                break;
            case '>':
                escaped += "&gt;";
                break;
            case '"':
                escaped += "&quot;";
                break;
            default:
                escaped += letter;
            }
        }

        return escaped;
    }

    std::string base64(std::string_view data)
    {
        static constexpr char kLetters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string encoded;

        for (std::size_t index = 0; index < data.size(); index += 3)
        {
            uint32_t chunk = static_cast<uint8_t>(data[index]) << 16;

            chunk |= index + 1 < data.size() ? static_cast<uint8_t>(data[index + 1]) << 8 : 0;
            chunk |= index + 2 < data.size() ? static_cast<uint8_t>(data[index + 2]) : 0;
            encoded += kLetters[(chunk >> 18) & 63];
            encoded += kLetters[(chunk >> 12) & 63];
            encoded += index + 1 < data.size() ? kLetters[(chunk >> 6) & 63] : '=';
            encoded += index + 2 < data.size() ? kLetters[chunk & 63] : '=';
        }

        return encoded;
    }

    // Mail lines stay short, base64 is cut into lines of 76
    std::string wrapped(const std::string &encoded)
    {
        std::string lines;

        for (std::size_t index = 0; index < encoded.size(); index += 76)
        {
            lines += encoded.substr(index, 76) + "\r\n";
        }

        return lines;
    }

    // A header with letters outside of ASCII, like a Turkish subject
    std::string header_text(const std::string &text)
    {
        bool plain = std::ranges::all_of(text, [](char letter) { return static_cast<unsigned char>(letter) < 128; });

        return plain ? text : "=?UTF-8?B?" + base64(text) + "?=";
    }

    // The address inside "Name <address>", or the whole text
    std::string address_of(const std::string &mailbox)
    {
        auto open = mailbox.find('<');
        auto close = mailbox.find('>', open);

        return open != std::string::npos && close != std::string::npos ? mailbox.substr(open + 1, close - open - 1) : mailbox;
    }

    std::string mailbox_header(const std::string &mailbox)
    {
        auto open = mailbox.find('<');

        if (open == std::string::npos)
        {
            return mailbox;
        }

        std::string name = mailbox.substr(0, open);

        while (!name.empty() && name.back() == ' ')
        {
            name.pop_back();
        }

        return name.empty() ? mailbox : header_text(name) + " <" + address_of(mailbox) + ">";
    }

    std::string text_of(const json &values, const char *name)
    {
        auto field = values.find(name);

        return field != values.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // Every mail in both languages, a value that is missing stays empty
    Content content_of(const std::string &template_name, const std::string &language, const json &values, const std::string &site)
    {
        bool tr = language == "tr";
        std::string name = text_of(values, "name");
        std::string game = text_of(values, "game");
        std::string hello = name.empty() ? (tr ? "Merhaba," : "Hello,") : (tr ? "Merhaba " + name + "," : "Hi " + name + ",");
        std::string dashboard = site + "/dashboard";
        std::string login = site + "/login";
        Content content;

        content.lines.push_back(hello);

        if (template_name == anteiku::mail::templates::kWelcome)
        {
            content.tone = kHappy;
            content.character = "login";

            if (tr)
            {
                content.subject = "Anteiku'ya hoş geldin";
                content.kicker = "Hesabın hazır";
                content.title = "Hoş geldin!";
                content.lines.push_back("Hesabın açıldı. İlk oyununu oluştur, SDK sayfasındaki anahtarla birkaç dakikada ilk çağrını yap.");
                content.button = "Panele git";
            }
            else
            {
                content.subject = "Welcome to Anteiku";
                content.kicker = "Your account is ready";
                content.title = "Welcome aboard!";
                content.lines.push_back("Your account is open. Create your first game and make your first call with the key on its SDK page in a few minutes.");
                content.button = "Open the panel";
            }

            content.link = dashboard;
        }
        else if (template_name == anteiku::mail::templates::kSignedIn)
        {
            content.tone = kCareful;
            content.character = "dashboard";
            content.subject = tr ? "Hesabına giriş yapıldı" : "New sign in to your account";
            content.kicker = tr ? "Güvenlik" : "Security";
            content.title = tr ? "Yeni bir giriş" : "A new sign in";
            content.lines.push_back(tr ? "Anteiku hesabına az önce giriş yapıldı." : "Someone just signed in to your Anteiku account.");
            content.facts = {{tr ? "Zaman" : "When", text_of(values, "time") + " UTC"}, {tr ? "Adres" : "Address", text_of(values, "address")}};
            content.note = tr ? "Bu sen değilsen hemen şifreni değiştir ve bu maile cevap yaz." : "If this wasn't you, change your password right away and answer this mail.";
        }
        else if (template_name == anteiku::mail::templates::kPreRegistered)
        {
            content.tone = kHappy;
            content.character = "adventure";
            content.subject = tr ? "Ön kaydını aldık" : "We got your pre-registration";
            content.kicker = tr ? "Ön kayıt" : "Pre-registration";
            content.title = tr ? "Listedesin" : "You're on the list";
            content.lines.push_back(tr ? "Ön kaydını aldık. Admin onayladığında sana yine yazacağız, sonra seçtiğin şifreyle giriş yapabilirsin."
                                       : "We got your pre-registration. We'll write again once it is approved, then sign in with the password you picked.");
        }
        else if (template_name == anteiku::mail::templates::kPreApproved)
        {
            content.tone = kGood;
            content.character = "action";
            content.subject = tr ? "Ön kaydın onaylandı" : "Your pre-registration was approved";
            content.kicker = tr ? "Onaylandı" : "Approved";
            content.title = tr ? "İçeridesin!" : "You're in!";
            content.lines.push_back(tr ? "Ön kaydın onaylandı ve hesabın açıldı. Kayıtta seçtiğin şifreyle giriş yapabilirsin."
                                       : "Your pre-registration was approved and your account is open. Sign in with the password you picked.");
            content.button = tr ? "Giriş yap" : "Sign in";
            content.link = login;
        }
        else if (template_name == anteiku::mail::templates::kPreRejected)
        {
            content.tone = kSad;
            content.character = "empty";
            content.subject = tr ? "Ön kaydın hakkında" : "About your pre-registration";
            content.kicker = tr ? "Ön kayıt" : "Pre-registration";
            content.title = tr ? "Bu sefer olmadı" : "Not this time";
            content.lines.push_back(tr ? "Üzgünüz, ön kaydın şu an için onaylanmadı." : "We're sorry, your pre-registration wasn't approved for now.");
        }
        else if (template_name == anteiku::mail::templates::kGameCreated)
        {
            content.tone = kHappy;
            content.character = "rpg";
            content.subject = tr ? game + " oluşturuldu" : game + " is ready";
            content.kicker = tr ? "Yeni oyun" : "New game";
            content.title = game;
            content.lines.push_back(tr ? "Oyunun hazır. Oyun anahtarı panelde SDK sayfasında." : "Your game is ready. Its game key is on the SDK page of the panel.");
            content.facts = {{tr ? "Oyun" : "Game", game}};

            if (!text_of(values, "region").empty())
            {
                content.facts.emplace_back(tr ? "Bölge" : "Region", text_of(values, "region"));
            }

            content.button = tr ? "Oyunu aç" : "Open the game";
            content.link = dashboard;
        }
        else if (template_name == anteiku::mail::templates::kGameDeleted)
        {
            content.tone = kSad;
            content.character = "empty";
            content.subject = tr ? game + " silindi" : game + " was deleted";
            content.kicker = tr ? "Oyun silindi" : "Game deleted";
            content.title = game;
            content.lines.push_back(tr ? "Oyun silindi. Oyuncuları giriş yapamaz ve döngüleri durdu." : "The game was deleted. Its players can't sign in and its loops stopped.");
            content.facts = {{tr ? "Tamamen silinir" : "Gone for good on", text_of(values, "purge")}};
            content.note = tr ? "O güne kadar oyuncular, kayıtlar ve dosyalar saklanır. Bunu sen yapmadıysan hemen bu maile cevap yaz."
                              : "Players, saves and files are kept until then. If this wasn't you, answer this mail right away.";
        }
        else if (template_name == anteiku::mail::templates::kSecurityChanged)
        {
            std::string change;

            if (text_of(values, "change") == "auth_method")
            {
                std::string method = text_of(values, "method");
                bool on = values.value("enabled", false);
                std::string label = method == "email_password" ? (tr ? "E-posta ve şifre" : "Email and password") : method == "guest" ? (tr ? "Misafir" : "Guest") : method;

                content.facts = {{tr ? "Giriş yöntemi" : "Sign in method", label}, {tr ? "Durum" : "Now", on ? (tr ? "Açık" : "On") : (tr ? "Kapalı" : "Off")}};
                change = tr ? label + " giriş yöntemi " + (on ? "açıldı." : "kapatıldı.") : "The sign in method " + label + " was turned " + (on ? "on." : "off.");
            }
            else
            {
                int days = values.value("days", 0);

                content.facts = {{tr ? "Token türü" : "Token type", text_of(values, "type")},
                                 {tr ? "Geçerlilik" : "Lasts", days == 0 ? (tr ? "Süresiz" : "Forever") : std::to_string(days) + (tr ? " gün" : " days")}};
                change = tr ? "Oyuncu token ayarları değişti." : "The token settings of players changed.";
            }

            content.tone = kCareful;
            content.character = "survival";
            content.subject = tr ? game + " için güvenlik ayarı değişti" : "A security setting of " + game + " changed";
            content.kicker = game;
            content.title = tr ? "Bir güvenlik ayarı değişti" : "A security setting changed";
            content.lines.push_back(change);
            content.facts.insert(content.facts.begin(), {tr ? "Oyun" : "Game", game});
            content.note = tr ? "Bu değişikliği sen yapmadıysan hemen kontrol et." : "If you didn't make this change, check it right away.";
            content.button = tr ? "Oyunu aç" : "Open the game";
            content.link = dashboard;
        }
        else if (template_name == anteiku::mail::templates::kPlanChanged)
        {
            std::string plan = text_of(values, "plan");

            content.tone = kGood;
            content.character = "action";
            content.subject = tr ? "Planın değişti" : "Your plan changed";
            content.kicker = tr ? "Plan" : "Plan";
            content.title = tr ? "Yeni planın " + plan : "Your plan is now " + plan;
            content.lines.push_back(tr ? "Bütün oyunların yeni limitleri hemen kullanıyor." : "Every game of yours uses its limits right away.");
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else if (template_name == anteiku::mail::templates::kAccountHeld)
        {
            bool banned = text_of(values, "status") == "banned";
            std::string until = text_of(values, "until");
            std::string reason = text_of(values, "reason");

            content.tone = kSad;
            content.character = "empty";
            content.subject = tr ? "Hesabın hakkında" : "About your account";
            content.kicker = tr ? "Hesap" : "Account";
            content.title = banned ? (tr ? "Hesabın kapatıldı" : "Your account was banned") : (tr ? "Hesabın askıya alındı" : "Your account was suspended");
            content.lines.push_back(tr ? "Oyunların durdu, oyuncuları şu an bağlanamıyor. Hesabından hiçbir şey silinmedi."
                                       : "Your games stopped and their players can't connect now. Nothing of your account was deleted.");
            content.facts = {{tr ? "Bitiş" : "Until", until.empty() ? (tr ? "Süresiz" : "For good") : until}};

            if (!reason.empty())
            {
                content.facts.emplace_back(tr ? "Sebep" : "Reason", reason);
            }

            content.note = tr ? "Bir yanlışlık olduğunu düşünüyorsan bu maile cevap yaz." : "If you think this is a mistake, answer this mail.";
        }
        else if (template_name == anteiku::mail::templates::kAccountReleased)
        {
            content.tone = kGood;
            content.character = "login";
            content.subject = tr ? "Hesabın yeniden açıldı" : "Your account is open again";
            content.kicker = tr ? "Hesap" : "Account";
            content.title = tr ? "Tekrar hoş geldin" : "Welcome back";
            content.lines.push_back(tr ? "Hesabın yeniden açıldı, oyunların çalışıyor." : "Your account is open again and your games run.");
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else
        {
            content.subject = template_name;
            content.title = template_name;
        }

        return content;
    }

    // A rounded card in the colors of the site, with a character on its colored top
    // Tables and inline styles, mail apps ignore most of CSS, the fonts of the site come where the app allows them
    std::string html_of(const Content &content, bool tr, const std::string &site, const std::string &reply_to, bool logo, bool with_character)
    {
        const std::string body_font = "'DM Sans',Helvetica,Arial,sans-serif";
        const std::string display_font = "'Fredoka','DM Sans',Helvetica,Arial,sans-serif";
        std::string paragraphs;

        for (std::size_t index = 0; index < content.lines.size(); index++)
        {
            paragraphs += "<p style=\"margin:0 0 14px;font-family:" + body_font + ";font-size:16px;line-height:1.65;color:" + (index == 0 ? "#17151f" : "#4a4655") + "\">" +
                          escape(content.lines[index]) + "</p>";
        }

        std::string facts;

        if (!content.facts.empty())
        {
            facts = "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"margin:6px 0 18px;border-radius:18px;background:rgba(23,21,31,0.045);border-collapse:separate\">";

            for (std::size_t index = 0; index < content.facts.size(); index++)
            {
                std::string border = index + 1 < content.facts.size() ? "border-bottom:1px solid rgba(23,21,31,0.07);" : "";

                facts += "<tr><td style=\"padding:13px 18px;" + border + "font-family:" + body_font + ";font-size:13px;color:#7a7585;width:38%\">" + escape(content.facts[index].first) +
                         "</td><td style=\"padding:13px 18px;" + border + "font-family:" + body_font + ";font-size:15px;font-weight:700;color:#17151f\">" + escape(content.facts[index].second) +
                         "</td></tr>";
            }

            facts += "</table>";
        }

        std::string button = content.button.empty() ? ""
                                                    : "<table role=\"presentation\" cellpadding=\"0\" cellspacing=\"0\" style=\"margin:8px 0 4px\"><tr><td style=\"border-radius:999px;background:#17151f\">"
                                                      "<a href=\"" + escape(content.link) + "\" style=\"display:inline-block;padding:14px 28px;font-family:" + display_font +
                                                          ";font-size:16px;font-weight:600;color:#ffffff;text-decoration:none\">" + escape(content.button) + " &rarr;</a></td></tr></table>";

        std::string note = content.note.empty() ? ""
                                                : "<p style=\"margin:18px 0 0;padding:14px 16px;border-radius:16px;background:rgba(23,21,31,0.035);font-family:" + body_font +
                                                      ";font-size:14px;line-height:1.55;color:#5d5966\">" + escape(content.note) + "</p>";

        std::string character = !with_character ? ""
                                                : "<img src=\"cid:" + content.character + "@anteiku\" width=\"120\" alt=\"\" style=\"display:block;width:120px;height:auto;border:0\">";
        std::string mark = !logo ? "" : "<td style=\"vertical-align:middle;padding-right:9px\"><img src=\"cid:logo@anteiku\" width=\"28\" height=\"28\" alt=\"\" style=\"display:block;border:0\"></td>";

        std::string footer = tr ? "Bu maili Anteiku hesabınla ilgili olduğu için aldın." : "You get this mail because it is about your Anteiku account.";
        std::string host = site.substr(site.find("://") == std::string::npos ? 0 : site.find("://") + 3);
        std::string help = reply_to.empty() ? "" : " &middot; <a href=\"mailto:" + escape(reply_to) + "\" style=\"color:#7a7585;text-decoration:underline\">" + (tr ? "Destek" : "Support") + "</a>";

        return "<!doctype html><html lang=\"" + std::string(tr ? "tr" : "en") +
               "\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><meta name=\"color-scheme\" content=\"light\">"
               "<link href=\"https://fonts.googleapis.com/css2?family=DM+Sans:wght@400;700&family=Fredoka:wght@600&display=swap\" rel=\"stylesheet\"></head>"
               "<body style=\"margin:0;padding:0\">"
               "<div style=\"display:none;max-height:0;overflow:hidden\">" + escape(content.lines.size() > 1 ? content.lines[1] : content.title) + "</div>"
               "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\"><tr><td align=\"center\" style=\"padding:24px 14px 32px\">"
               "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"max-width:540px\">"
               // The name of the site on top, like the header of the site
               "<tr><td style=\"padding:0 6px 18px\"><table role=\"presentation\" cellpadding=\"0\" cellspacing=\"0\"><tr>" +
               mark + "<td style=\"vertical-align:middle;font-family:" + display_font + ";font-size:22px;font-weight:600;color:#17151f\">Anteiku</td>"
               "</tr></table></td></tr>"
               // The card: a colored top with the title and a character, then the text
               "<tr><td>"
               "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\"><tr>"
               "<td style=\"padding:30px 0 0 32px;background:" + content.tone.band + ";border-radius:28px 0 0 28px;vertical-align:bottom\">"
               "<p style=\"margin:0 0 8px;font-family:" + body_font + ";font-size:13px;font-weight:700;color:" + content.tone.accent + "\">" + escape(content.kicker) + "</p>"
               "<h1 style=\"margin:0 0 28px;font-family:" + display_font + ";font-size:28px;line-height:1.12;font-weight:600;color:#17151f\">" + escape(content.title) + "</h1></td>"
               "<td width=\"150\" style=\"padding:18px 22px 0 0;background:" + content.tone.band + ";border-radius:0 28px 28px 0;vertical-align:bottom\" align=\"right\">" + character + "</td>"
               "</tr></table>"
               "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\"><tr><td style=\"padding:26px 32px 8px\">" +
               paragraphs + facts + button + note +
               "</td></tr></table></td></tr>"
               // What the mail is about and where to ask
               "<tr><td style=\"padding:20px 10px 0;font-family:" + body_font + ";font-size:13px;line-height:1.6;color:#8a8594;text-align:center\">" + escape(footer) +
               "<br><a href=\"" + escape(site) + "\" style=\"color:#7a7585;text-decoration:underline\">" + escape(host) + "</a>" + help + "</td></tr>"
               "</table></td></tr></table></body></html>";
    }

    std::string plain_of(const Content &content)
    {
        std::string text = content.title + "\n\n";

        for (const std::string &line : content.lines)
        {
            text += line + "\n\n";
        }

        for (const auto &[label, value] : content.facts)
        {
            text += label + ": " + value + "\n";
        }

        text += content.facts.empty() ? "" : "\n";
        text += content.button.empty() ? "" : content.button + ": " + content.link + "\n\n";

        return content.note.empty() ? text : text + content.note + "\n";
    }

    // The pictures go inside the mail, a mail app shows them without reaching the site, a server on localhost too
    const std::string &picture(const std::string &name)
    {
        static std::mutex pictures_mutex;
        static std::map<std::string, std::string> pictures;
        std::scoped_lock lock(pictures_mutex);
        auto found = pictures.find(name);

        if (found == pictures.end())
        {
            std::ifstream file(std::string(ANTEIKU_SOURCE_DIR "/mail/") + name + ".png", std::ios::binary);

            found = pictures.emplace(name, std::string(std::istreambuf_iterator<char>(file), {})).first;
        }

        return found->second;
    }

    std::string attachment(const std::string &boundary, const std::string &name)
    {
        return "--" + boundary + "\r\nContent-Type: image/png; name=\"" + name + ".png\"\r\nContent-Transfer-Encoding: base64\r\nContent-ID: <" + name +
               "@anteiku>\r\nContent-Disposition: inline; filename=\"" + name + ".png\"\r\n\r\n" + wrapped(base64(picture(name)));
    }

    std::string message_of(const anteiku::core::Config &config, const std::string &to, const std::string &template_name, const Content &content, bool tr)
    {
        std::string boundary = "anteiku-" + anteiku::auth::random_token(12);
        std::string from = address_of(config.mail_from);
        std::string domain = from.substr(from.find('@') + 1);
        std::time_t now = std::time(nullptr);
        std::tm utc{};
        char date[64];

        gmtime_r(&now, &utc);
        std::strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S +0000", &utc);

        std::string message = std::string("Date: ") + date + "\r\n" + "From: " + mailbox_header(config.mail_from) + "\r\n" + "To: <" + to + ">\r\n" +
                              (config.mail_reply_to.empty() ? "" : "Reply-To: " + mailbox_header(config.mail_reply_to) + "\r\n") + "Subject: " + header_text(content.subject) +
                              "\r\n" + "Message-ID: <" + anteiku::auth::random_token(16) + "@" + domain + ">\r\n" + "X-Anteiku-Mail: " + template_name + "\r\n" + "MIME-Version: 1.0\r\n" +
                              "Content-Type: multipart/alternative; boundary=\"" + boundary + "\"\r\n\r\n";

        message += "--" + boundary + "\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" + wrapped(base64(plain_of(content)));
        // The HTML and its pictures belong together, a mail app that only reads text skips all of them
        std::string related = "anteiku-" + anteiku::auth::random_token(12);
        bool logo = !picture("logo").empty();
        bool character = !content.character.empty() && !picture(content.character).empty();

        message += "--" + boundary + "\r\nContent-Type: multipart/related; boundary=\"" + related + "\"\r\n\r\n";
        message += "--" + related + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" +
                   wrapped(base64(html_of(content, tr, config.public_url, address_of(config.mail_reply_to), logo, character)));
        message += logo ? attachment(related, "logo") : "";
        message += character ? attachment(related, content.character) : "";
        message += "--" + related + "--\r\n";
        message += "--" + boundary + "--\r\n";

        return message;
    }

    struct Upload
    {
        const std::string *data;
        std::size_t offset = 0;
    };

    std::size_t read_upload(char *buffer, std::size_t size, std::size_t count, void *pointer)
    {
        auto *upload = static_cast<Upload *>(pointer);
        std::size_t left = upload->data->size() - upload->offset;
        std::size_t taken = std::min(left, size * count);

        std::memcpy(buffer, upload->data->data() + upload->offset, taken);
        upload->offset += taken;

        return taken;
    }

    // One mail to the server of the config, the error is what curl said
    std::optional<std::string> deliver(const anteiku::core::Config &config, const std::string &to, const std::string &message)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string url = (config.smtp_security == "tls" ? "smtps://" : "smtp://") + config.smtp_host + ":" + std::to_string(config.smtp_port);
        std::string from = "<" + address_of(config.mail_from) + ">";
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> recipients(curl_slist_append(nullptr, ("<" + to + ">").c_str()), curl_slist_free_all);
        Upload upload{&message};

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_MAIL_FROM, from.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_MAIL_RCPT, recipients.get());
        curl_easy_setopt(curl.get(), CURLOPT_READFUNCTION, read_upload);
        curl_easy_setopt(curl.get(), CURLOPT_READDATA, &upload);
        curl_easy_setopt(curl.get(), CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);

        if (config.smtp_security == "starttls")
        {
            curl_easy_setopt(curl.get(), CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
        }

        if (!config.smtp_username.empty())
        {
            curl_easy_setopt(curl.get(), CURLOPT_USERNAME, config.smtp_username.c_str());
            curl_easy_setopt(curl.get(), CURLOPT_PASSWORD, config.smtp_password.c_str());
        }

        CURLcode result = curl_easy_perform(curl.get());

        return result == CURLE_OK ? std::nullopt : std::optional<std::string>(curl_easy_strerror(result));
    }

    std::optional<anteiku::core::Config> current()
    {
        std::scoped_lock lock(mutex);

        return server;
    }

    void send_waiting(Database &database, const anteiku::core::Config &config)
    {
        auto site = anteiku::site::settings();
        std::string address = config.public_url;

        for (const auto &row : database.query("SELECT id, to_address, template, language, values::text, attempts FROM mail_outbox "
                                              "WHERE sent_at IS NULL AND next_at <= now() ORDER BY id LIMIT $1",
                                              {std::to_string(kBatch)}))
        {
            json values = json::parse(*row[4], nullptr, false);
            bool tr = *row[3] == "tr";
            Content content = content_of(*row[2], *row[3], values.is_object() ? values : json::object(), address);
            auto failed = deliver(config, *row[1], message_of(config, *row[1], *row[2], content, tr));

            if (!failed)
            {
                database.query("UPDATE mail_outbox SET sent_at = now(), attempts = attempts + 1, last_error = NULL WHERE id = $1", {*row[0]});
                continue;
            }

            // A mail server that is away gets more and more time, a mail that waited a day goes
            int attempts = std::stoi(*row[5]) + 1;
            int minutes = std::min(1 << std::min(attempts, 8), kMaxDelayMinutes);

            std::cerr << "mail to " << *row[1] << " failed: " << *failed << std::endl;
            database.query("UPDATE mail_outbox SET attempts = $2, last_error = $3, next_at = now() + $4::int * interval '1 minute' WHERE id = $1",
                           {*row[0], std::to_string(attempts), *failed, std::to_string(minutes)});
        }

        database.query(std::format("DELETE FROM mail_outbox WHERE (sent_at IS NOT NULL AND sent_at < now() - interval '{}') OR (sent_at IS NULL AND created_at < now() - interval '{}')",
                                   kKeepSentFor, kGiveUpAfter));
    }
} // namespace

/**
 * Remember the mail server
 */
void anteiku::mail::configure(const core::Config &config)
{
    std::scoped_lock lock(mutex);

    server = config;
}

/**
 * Is a mail server set
 */
bool anteiku::mail::enabled()
{
    auto config = current();

    return config && !config->smtp_host.empty();
}

/**
 * Put a mail in line
 */
void anteiku::mail::send(Database &database, const std::string &to, const char *template_name, const json &values)
{
    if (to.find('@') == std::string::npos)
    {
        return;
    }

    if (!enabled())
    {
        std::cerr << "mail off, " << template_name << " to " << to << " isn't sent" << std::endl;
        return;
    }

    // A mail must never break what it tells about, the line in the log is enough
    try
    {
        database.query("INSERT INTO mail_outbox (to_address, template, language, values) VALUES ($1, $2, $3, $4::jsonb)",
                       {to, template_name, anteiku::site::settings()->language, values.dump()});
    }
    catch (const std::exception &error)
    {
        std::cerr << "mail to " << to << " couldn't wait: " << error.what() << std::endl;
    }
}

/**
 * Put a mail in line for an account
 */
void anteiku::mail::send_to_user(Database &database, const std::string &user_id, const char *template_name, const json &values)
{
    auto rows = database.query("SELECT COALESCE(email, ''), display_name FROM users WHERE id::text = $1", {user_id});

    if (rows.empty() || rows.front()[0]->empty())
    {
        return;
    }

    json filled = values;

    if (!filled.contains("name"))
    {
        filled["name"] = *rows.front()[1];
    }

    send(database, *rows.front()[0], template_name, filled);
}

/**
 * The address of the visitor
 */
std::string anteiku::mail::client_address(const http::Request &request)
{
    std::string_view told = request.header("X-Anteiku-Client");
    bool local = request.peer.starts_with("127.") || request.peer == "::1" || request.peer.starts_with("::ffff:127.");

    return std::string(local && !told.empty() ? told : request.peer);
}

/**
 * Send what waits
 */
void anteiku::mail::run(std::stop_token stop)
{
    std::mutex wait_mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(wait_mutex);

    while (!wake.wait_for(lock, stop, kRound, [] { return false; }))
    {
        auto config = current();

        if (!config || config->smtp_host.empty())
        {
            continue;
        }

        try
        {
            send_waiting(anteiku::db::thread_connection(), *config);
        }
        catch (const std::exception &error)
        {
            std::cerr << "mail failed: " << error.what() << std::endl;
        }
    }
}
