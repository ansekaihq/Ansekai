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

    // What a mail says, in the language of the site
    struct Content
    {
        std::string subject;
        std::string title;
        std::vector<std::string> lines;
        std::string button;
        std::string link;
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

        if (template_name == anteiku::mail::templates::kWelcome)
        {
            return tr ? Content{"Anteiku'ya hoş geldin", "Hoş geldin", {hello, "Hesabın açıldı. İlk oyununu oluşturup birkaç dakikada ilk çağrını yapabilirsin."}, "Panele git", dashboard}
                      : Content{"Welcome to Anteiku", "Welcome aboard", {hello, "Your account is ready. Create your first game and make your first call in a few minutes."}, "Open the panel", dashboard};
        }

        if (template_name == anteiku::mail::templates::kSignedIn)
        {
            std::string when = text_of(values, "time");
            std::string where = text_of(values, "address");

            return tr ? Content{"Hesabına giriş yapıldı",
                                "Yeni bir giriş",
                                {hello, "Hesabına " + when + " (UTC) tarihinde " + where + " adresinden giriş yapıldı.", "Bu sen değilsen hemen şifreni değiştir ve bize yaz."},
                                "",
                                ""}
                      : Content{"New sign in to your account",
                                "A new sign in",
                                {hello, "Someone signed in to your account on " + when + " UTC from " + where + ".", "If this wasn't you, change your password right away and write to us."},
                                "",
                                ""};
        }

        if (template_name == anteiku::mail::templates::kPreRegistered)
        {
            return tr ? Content{"Ön kaydını aldık", "Listedesin", {hello, "Ön kaydını aldık. Admin onayladığında sana haber vereceğiz, sonra seçtiğin şifreyle giriş yapabilirsin."}, "", ""}
                      : Content{"We got your pre-registration",
                                "You're on the list",
                                {hello, "We got your pre-registration. We'll let you know once it is approved, then sign in with the password you picked."},
                                "",
                                ""};
        }

        if (template_name == anteiku::mail::templates::kPreApproved)
        {
            return tr ? Content{"Ön kaydın onaylandı", "İçeridesin", {hello, "Ön kaydın onaylandı ve hesabın açıldı. Kayıtta seçtiğin şifreyle giriş yapabilirsin."}, "Giriş yap", login}
                      : Content{"Your pre-registration was approved", "You're in", {hello, "Your pre-registration was approved and your account is ready. Sign in with the password you picked."}, "Sign in", login};
        }

        if (template_name == anteiku::mail::templates::kPreRejected)
        {
            return tr ? Content{"Ön kaydın hakkında", "Ön kaydın onaylanmadı", {hello, "Üzgünüz, ön kaydın şu an için onaylanmadı."}, "", ""}
                      : Content{"About your pre-registration", "Your pre-registration wasn't approved", {hello, "We're sorry, your pre-registration wasn't approved for now."}, "", ""};
        }

        if (template_name == anteiku::mail::templates::kGameCreated)
        {
            std::string region = text_of(values, "region");
            std::string where = region.empty() ? "" : (tr ? " " + region + " bölgesinde" : " in " + region);

            return tr ? Content{game + " oluşturuldu", "Yeni oyunun hazır", {hello, game + " oyunu" + where + " oluşturuldu. Oyun anahtarı panelde SDK sayfasında."}, "Oyunu aç", dashboard}
                      : Content{game + " is ready", "Your new game is ready", {hello, game + " was created" + where + ". Its game key is on the SDK page of the panel."}, "Open the game", dashboard};
        }

        if (template_name == anteiku::mail::templates::kGameDeleted)
        {
            std::string purge = text_of(values, "purge");

            return tr ? Content{game + " silindi",
                                "Bir oyun silindi",
                                {hello, game + " silindi. Oyuncuları giriş yapamaz ve döngüleri durdu. Oyuncuları, kayıtları ve dosyaları " + purge + " tarihinde tamamen silinecek.", "Bu sen değilsen hemen bize yaz."},
                                "",
                                ""}
                      : Content{game + " was deleted",
                                "A game was deleted",
                                {hello, game + " was deleted. Its players can't sign in and its loops stopped. Its players, saves and files go for good on " + purge + ".", "If this wasn't you, write to us right away."},
                                "",
                                ""};
        }

        if (template_name == anteiku::mail::templates::kSecurityChanged)
        {
            std::string change;
            std::string kind = text_of(values, "change");

            if (kind == "auth_method")
            {
                std::string method = text_of(values, "method");
                bool on = values.value("enabled", false);
                std::string label = method == "email_password" ? (tr ? "E-posta ve şifre" : "Email and password") : method == "guest" ? (tr ? "Misafir" : "Guest") : method;

                change = tr ? label + " giriş yöntemi " + (on ? "açıldı." : "kapatıldı.") : "The sign in method " + label + " was turned " + (on ? "on." : "off.");
            }
            else
            {
                std::string days = std::to_string(values.value("days", 0));

                change = tr ? "Oyuncu token'ları artık " + text_of(values, "type") + " ve " + (days == "0" ? "süresiz." : days + " gün geçerli.")
                            : "Player tokens are now " + text_of(values, "type") + " and last " + (days == "0" ? "forever." : days + " days.");
            }

            return tr ? Content{game + " için güvenlik ayarı değişti", "Bir güvenlik ayarı değişti", {hello, game + ": " + change, "Bu değişikliği sen yapmadıysan hemen kontrol et."}, "Oyunu aç", dashboard}
                      : Content{"A security setting of " + game + " changed", "A security setting changed", {hello, game + ": " + change, "If you didn't make this change, check it right away."}, "Open the game", dashboard};
        }

        if (template_name == anteiku::mail::templates::kPlanChanged)
        {
            std::string plan = text_of(values, "plan");

            return tr ? Content{"Planın değişti", "Yeni planın " + plan, {hello, "Hesabının planı artık " + plan + ". Bütün oyunların yeni limitleri hemen kullanıyor."}, "Panele git", dashboard}
                      : Content{"Your plan changed", "Your plan is now " + plan, {hello, "The plan of your account is now " + plan + ". Every game of yours uses its limits right away."}, "Open the panel", dashboard};
        }

        if (template_name == anteiku::mail::templates::kAccountHeld)
        {
            bool banned = text_of(values, "status") == "banned";
            std::string until = text_of(values, "until");
            std::string reason = text_of(values, "reason");
            std::vector<std::string> lines = {hello};

            if (tr)
            {
                lines.push_back(std::string("Hesabın ") + (banned ? "kapatıldı" : "askıya alındı") + (until.empty() ? "." : ", " + until + " tarihine kadar."));
                lines.push_back("Oyunların durdu, oyuncuları şu an bağlanamıyor. Hesabından hiçbir şey silinmedi.");
            }
            else
            {
                lines.push_back(std::string("Your account was ") + (banned ? "banned" : "suspended") + (until.empty() ? "." : " until " + until + "."));
                lines.push_back("Your games stopped and their players can't connect now. Nothing of your account was deleted.");
            }

            if (!reason.empty())
            {
                lines.push_back((tr ? "Sebep: " : "Reason: ") + reason);
            }

            return tr ? Content{"Hesabın hakkında", banned ? "Hesabın kapatıldı" : "Hesabın askıya alındı", lines, "", ""}
                      : Content{"About your account", banned ? "Your account was banned" : "Your account was suspended", lines, "", ""};
        }

        if (template_name == anteiku::mail::templates::kAccountReleased)
        {
            return tr ? Content{"Hesabın yeniden açıldı", "Tekrar hoş geldin", {hello, "Hesabın yeniden açıldı, oyunların çalışıyor."}, "Panele git", dashboard}
                      : Content{"Your account is open again", "Welcome back", {hello, "Your account is open again and your games run."}, "Open the panel", dashboard};
        }

        return {template_name, template_name, {hello}, "", ""};
    }

    // A plain card in the colors of the site, tables and inline styles because mail apps ignore most of CSS
    std::string html_of(const Content &content, bool tr)
    {
        std::string paragraphs;

        for (const std::string &line : content.lines)
        {
            paragraphs += "<p style=\"margin:0 0 14px;font-size:16px;line-height:1.6;color:#3d3947\">" + escape(line) + "</p>";
        }

        std::string button = content.button.empty() ? ""
                                                    : "<p style=\"margin:24px 0 0\"><a href=\"" + escape(content.link) +
                                                          "\" style=\"display:inline-block;padding:13px 26px;border-radius:999px;background:#17151f;color:#ffffff;font-weight:700;text-decoration:none\">" +
                                                          escape(content.button) + "</a></p>";

        std::string footer = tr ? "Bu maili Anteiku hesabınla ilgili olduğu için aldın." : "You get this mail because it is about your Anteiku account.";

        return "<!doctype html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"></head>"
               "<body style=\"margin:0;padding:0;background:#f6f3ee;font-family:Arial,Helvetica,sans-serif\">"
               "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"background:#f6f3ee\"><tr><td align=\"center\" style=\"padding:36px 16px\">"
               "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"max-width:520px\">"
               "<tr><td style=\"padding:0 8px 18px;font-size:22px;font-weight:800;color:#5b4bff\">Anteiku</td></tr>"
               "<tr><td style=\"padding:34px 32px;border-radius:28px;background:#ffffff\">"
               "<h1 style=\"margin:0 0 18px;font-size:28px;line-height:1.15;color:#17151f\">" +
               escape(content.title) + "</h1>" + paragraphs + button +
               "</td></tr>"
               "<tr><td style=\"padding:18px 8px;font-size:13px;line-height:1.5;color:#8a8594\">" +
               escape(footer) + "</td></tr></table></td></tr></table></body></html>";
    }

    std::string plain_of(const Content &content)
    {
        std::string text = content.title + "\n\n";

        for (const std::string &line : content.lines)
        {
            text += line + "\n\n";
        }

        return content.button.empty() ? text : text + content.button + ": " + content.link + "\n";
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
        message += "--" + boundary + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" + wrapped(base64(html_of(content, tr)));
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
