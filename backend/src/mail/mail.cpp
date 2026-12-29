#include "ansekai/mail/mail.hpp"

#include "ansekai/auth/codes.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/wire/wire.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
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
#include <string_view>
#include <thread>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::chrono::seconds kRound(3);
constexpr int kSenders = 4;         // Mail servers take a moment for each mail, some go out side by side
constexpr int kBatch = 5;           // Mails a sender takes at once
constexpr int kClaimMinutes = 5;    // A mail a sender took is free again after this, a server that stopped in the middle sends it then
constexpr int kOldestEvery = 4;     // One batch in this many takes what waits longest, a flood of codes doesn't hold back the rest for good
constexpr long kTimeoutSeconds = 20;
constexpr int kMaxDelayMinutes = 180;
constexpr const char *kGiveUpAfter = "1 day";
constexpr const char *kKeepSentFor = "30 days";
constexpr std::chrono::minutes kCleanEvery(1);

namespace
{
    std::mutex mutex;
    std::optional<ansekai::core::Config> server; // Only the mail fields count

    // What a mail says, the subject names it and the card shows the rest
    struct Content
    {
        std::string subject;
        std::string title; // The first line of the text part
        std::vector<std::string> lines;
        std::vector<std::pair<std::string, std::string>> facts; // Shown in a box, like the time and the address of a sign in
        std::string button;
        std::string link;
        std::string note; // Smaller, under the button
        std::string why;  // Why somebody gets it who has no account here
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

    // The name anyone gives at sign up goes into a mail signed by the site: a sentence or a link there would read like ours, so only a
    // short name of letters, digits and spaces is used, anything else gets a hello without it
    std::string greeting_name(const std::string &name)
    {
        if (name.size() > 32 || !ansekai::wire::utf8(name))
        {
            return "";
        }

        for (std::size_t index = 0; index < name.size();)
        {
            auto byte = static_cast<unsigned char>(name[index]);

            if (byte < 128)
            {
                if (!std::isalnum(byte) && byte != ' ' && byte != '-' && byte != '\'' && byte != '_')
                {
                    return "";
                }

                index++;
                continue;
            }

            // Letters of other alphabets start at U+00C0. Below are signs, and U+2000 to U+2BFF has the marks that turn text around, dots and slashes that
            // look like those of an address, arrows and pictures. From U+FE00 on come wide copies of the ASCII signs and more pictures
            std::size_t size = byte >= 0xf0 ? 4 : byte >= 0xe0 ? 3 : 2;
            uint32_t letter = byte & (0xffu >> (size + 1));

            for (std::size_t next = 1; next < size; next++)
            {
                letter = (letter << 6) | (static_cast<unsigned char>(name[index + next]) & 63);
            }

            if (letter < 0xc0 || (letter >= 0x2000 && letter < 0x2c00) || (letter >= 0x3000 && letter < 0x3040) || letter >= 0xe000)
            {
                return "";
            }

            index += size;
        }

        return name;
    }

    // What goes out first: a person waits for a code, and a flood of sign ups must not hold back the codes of accounts
    int priority_of(std::string_view template_name)
    {
        using namespace ansekai::mail::templates;

        if (template_name == kSignInCode || template_name == kResetCode || template_name == kEmailCode || template_name == kAdminCode)
        {
            return 0;
        }

        return template_name == kSignUpCode || template_name == kAccountExists ? 1 : 2;
    }

    // A header with letters outside of ASCII, like a Turkish subject. A line break would end the header and start another one: the title of an
    // alert a member sent could add headers to the mail of the admin, so none stays in any subject
    std::string header_text(std::string text)
    {
        std::ranges::replace_if(text, [](char letter) { return letter == '\r' || letter == '\n'; }, ' ');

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

    // Remove the server inside a sentence: remove the server. In Turkish the first word is often a name, it stays as it is
    std::string inside(std::string words, bool tr)
    {
        if (!tr && !words.empty())
        {
            words[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(words[0])));
        }

        return words;
    }

    // Every mail in both languages, a value that is missing stays empty
    Content content_of(const std::string &template_name, const std::string &language, const json &values, const std::string &site)
    {
        bool tr = language == "tr";
        std::string name = greeting_name(text_of(values, "name"));
        std::string game = text_of(values, "game");
        std::string hello = name.empty() ? (tr ? "Merhaba," : "Hello,") : (tr ? "Merhaba " + name + "," : "Hi " + name + ",");
        std::string dashboard = site + "/dashboard";
        std::string login = site + "/login";
        Content content;

        content.lines.push_back(hello);

        if (template_name == ansekai::mail::templates::kWelcome)
        {

            if (tr)
            {
                content.subject = "Ansekai'ye hoş geldin";
                content.title = "Hoş geldin!";
                content.lines.push_back("Hesabın açıldı. İlk oyununu oluştur, SDK sayfasındaki anahtarla birkaç dakikada ilk çağrını yap.");
                content.button = "Panele git";
            }
            else
            {
                content.subject = "Welcome to Ansekai";
                content.title = "Welcome aboard!";
                content.lines.push_back("Your account is open. Create your first game and make your first call with the key on its SDK page in a few minutes.");
                content.button = "Open the panel";
            }

            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kAlert)
        {
            std::string state = text_of(values, "state");
            std::string detail = text_of(values, "detail");

            content.subject = state + ": " + text_of(values, "title");
            content.title = text_of(values, "title");

            if (!detail.empty())
            {
                content.lines.push_back(detail);
            }

            content.note = tr ? "Bu uyarıların nereye gideceği admin panelinde, Kurulum sayfasında." : "Where these alerts go is on the Setup page of the admin side.";
        }
        else if (template_name == ansekai::mail::templates::kOverageLimit)
        {
            std::string game = text_of(values, "game");

            content.subject = tr ? "Aşım limitine ulaşıldı" : "An overage limit was reached";
            content.title = game.empty() ? (tr ? "Hesabın aşım limitine ulaştı" : "Your account reached its overage limit")
                                         : (tr ? game + " aşım limitine ulaştı" : game + " reached its overage limit");
            content.lines.push_back(tr ? "Ücretli kullanım ay sonuna kadar duruyor: eklentiler, döngüler, odalar, Realtime Database, önbellek, dosya indirmeleri ve kodunun Ansekai adresinden attığı mailler. Giriş, Player Data ve kod mailleri çalışmaya devam ediyor."
                                       : "Use that costs stops until the month ends: plugins, loops, rooms, the Realtime Database, the cache, file downloads and mails of your code from an address from Ansekai. Sign in, Player Data and mails with codes go on.");
            content.lines.push_back(tr ? "Devam etmesi için limitini ayarlardan yükseltebilirsin; döngüleri sonra yeniden başlat."
                                       : "Raise the limit in the settings to go on, then start the loops again.");
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kPaymentsChanged && !text_of(values, "prices").empty())
        {
            bool live = text_of(values, "prices") == "production";

            content.subject = tr ? (live ? "Canlı ortamın fiyatları değişti" : "Test ortamının fiyatları değişti") : (live ? "The live prices changed" : "The sandbox prices changed");
            content.title = content.subject;
            content.lines.push_back(tr ? "Planların hangi Paddle fiyatından satıldığı admin panelinden değiştirildi. Yeni satın alımlar bu fiyatlarla yapılıyor, mevcut abonelikler olduğu gibi kalıyor."
                                       : "The prices of Paddle the plans are sold for were changed on the admin side. New purchases take them, the subscriptions people have stay as they are.");
            content.facts = {{tr ? "Zaman" : "When", text_of(values, "time") + " UTC"}, {tr ? "Adres" : "Address", text_of(values, "address")}};
            content.note = tr ? "Bunu sen yapmadıysan hemen admin şifresini değiştir ve fiyatları geri al."
                              : "If this wasn't you, change the password of the admin right away and put the prices back.";
        }
        else if (template_name == ansekai::mail::templates::kPaymentsChanged && !text_of(values, "enabled").empty())
        {
            bool on = text_of(values, "enabled") == "on";

            content.subject = tr ? (on ? "Ödemeler açıldı" : "Ödemeler kapatıldı") : (on ? "Payments are on" : "Payments are off");
            content.title = content.subject;
            content.lines.push_back(tr ? (on ? "Bu sitede planlar yeniden satın alınabiliyor." : "Bu sitede artık plan satılmıyor, mevcut planlar olduğu gibi kalıyor.")
                                       : (on ? "Plans can be bought on this site again." : "Nothing is sold on this site anymore, the plans people have stay."));
            content.facts = {{tr ? "Zaman" : "When", text_of(values, "time") + " UTC"}, {tr ? "Adres" : "Address", text_of(values, "address")}};
            content.note = tr ? "Bunu sen yapmadıysan hemen admin şifresini değiştir ve geri al." : "If this wasn't you, change the password of the admin right away and switch it back.";
        }
        else if (template_name == ansekai::mail::templates::kPaymentsChanged)
        {
            bool live = text_of(values, "environment") == "production";

            content.subject = tr ? (live ? "Ödemeler canlı ortamda" : "Ödemeler test ortamında") : (live ? "Payments are live" : "Payments are in the sandbox");
            content.title = content.subject;
            content.lines.push_back(tr ? (live ? "Bu siteden yapılan satın alımlar artık gerçek kartlardan para çekiyor." : "Satın alımlar artık Paddle'ın test ortamında, gerçek para çekilmiyor.")
                                       : (live ? "Purchases on this site charge real cards from now on." : "Purchases run in the sandbox of Paddle from now on, no real money moves."));
            content.facts = {{tr ? "Zaman" : "When", text_of(values, "time") + " UTC"}, {tr ? "Adres" : "Address", text_of(values, "address")}};
            content.note = tr ? "Bunu sen yapmadıysan hemen admin şifresini değiştir ve ortamı geri al."
                              : "If this wasn't you, change the password of the admin right away and switch it back.";
        }
        else if (template_name == ansekai::mail::templates::kSignedIn)
        {
            content.subject = tr ? "Hesabına giriş yapıldı" : "New sign in to your account";
            content.title = tr ? "Yeni bir giriş" : "A new sign in";
            content.lines.push_back(tr ? "Ansekai hesabına az önce giriş yapıldı." : "Someone just signed in to your Ansekai account.");
            content.facts = {{tr ? "Zaman" : "When", text_of(values, "time") + " UTC"}, {tr ? "Adres" : "Address", text_of(values, "address")}};
            content.note = tr ? "Bu sen değilsen hemen şifreni değiştir ve bu maile cevap yaz." : "If this wasn't you, change your password right away and answer this mail.";
        }
        else if (template_name == ansekai::mail::templates::kSignInCode || template_name == ansekai::mail::templates::kSignUpCode ||
                 template_name == ansekai::mail::templates::kResetCode || template_name == ansekai::mail::templates::kEmailCode)
        {
            std::string minutes = std::to_string(values.value("minutes", 10));

            if (template_name == ansekai::mail::templates::kSignInCode)
            {
                content.subject = tr ? "Giriş kodun" : "Your sign in code";
                content.title = tr ? "Giriş kodun" : "Your sign in code";
                content.lines.push_back(tr ? "Ansekai'ye girmek için bu kodu yaz." : "Type this code to sign in to Ansekai.");
                content.note = tr ? "Kod " + minutes + " dakika geçerli. Giriş yapmaya çalışan sen değilsen şifren başkasının elinde olabilir, hemen değiştir."
                                  : "The code works for " + minutes + " minutes. If you aren't signing in, someone may have your password, change it right away.";
            }
            else if (template_name == ansekai::mail::templates::kSignUpCode)
            {
                content.subject = tr ? "E-postanı doğrula" : "Check your email";
                content.title = tr ? "E-postanı doğrula" : "Check your email";
                content.lines.push_back(tr ? "Hesabını açmak için bu kodu yaz." : "Type this code to open your account.");
                content.note = tr ? "Kod " + minutes + " dakika geçerli. Kaydı sen başlatmadıysan bu maili görmezden gel."
                                  : "The code works for " + minutes + " minutes. If you didn't sign up, ignore this mail.";
            }
            else if (template_name == ansekai::mail::templates::kEmailCode)
            {
                content.subject = tr ? "E-postanı doğrula" : "Confirm your email";
                content.title = tr ? "E-postanı doğrula" : "Confirm your email";
                content.lines.push_back(tr ? "Bu adresi Ansekai hesabına eklemek için bu kodu yaz." : "Type this code to add this email to your Ansekai account.");
                content.note = tr ? "Kod " + minutes + " dakika geçerli. Bu adresi sen eklemediysen bu maili görmezden gel."
                                  : "The code works for " + minutes + " minutes. If you didn't add this email, ignore this mail.";
            }
            else
            {
                content.subject = tr ? "Şifre sıfırlama kodun" : "Your password reset code";
                content.title = tr ? "Yeni şifre" : "A new password";
                content.lines.push_back(tr ? "Yeni şifreni belirlemek için bu kodu yaz." : "Type this code to set a new password.");
                content.note = tr ? "Kod " + minutes + " dakika geçerli. Şifre sıfırlamayı sen istemediysen bu maili görmezden gel, şifren değişmez."
                                  : "The code works for " + minutes + " minutes. If you didn't ask for a new password, ignore this mail and nothing changes.";
            }

            content.facts = {{tr ? "Kod" : "Code", text_of(values, "code")}};
        }
        else if (template_name == ansekai::mail::templates::kAdminCode || template_name == ansekai::mail::templates::kAdminDone)
        {
            bool done = template_name == ansekai::mail::templates::kAdminDone;
            std::vector<std::string> words;

            if (auto field = values.find("words"); field != values.end() && field->is_array())
            {
                for (const json &line : *field)
                {
                    words.push_back(line.is_string() ? line.get<std::string>() : "");
                }
            }

            // The subject says what the code is for: somebody who reads no further still sees that it is something else than what they do
            std::string what = words.empty() ? "" : inside(words.front(), tr);
            std::string minutes = std::to_string(values.value("minutes", 10));

            content.subject = done ? (tr ? "Admin tarafında yapıldı: " : "Done on the admin side: ") + what : "Ansekai admin: " + what;
            content.title = words.empty() ? content.subject : words.front();
            content.lines.push_back(done ? (tr ? "Admin tarafında az önce şu yapıldı:" : "This was just done on the admin side:")
                                         : (tr ? "Aşağıdaki kod yalnızca şunun için:" : "The code below is for this and nothing else:"));
            content.lines.insert(content.lines.end(), words.begin(), words.end());
            content.facts = {{tr ? "Hesap" : "Account", text_of(values, "account")}, {tr ? "Adres" : "Address", text_of(values, "address")}, {tr ? "Zaman" : "When", text_of(values, "time") + " UTC"}};

            if (done)
            {
                content.note = tr ? "Bunu yapan sen değilsen hemen şifreni değiştir, bu bütün oturumları kapatır." : "If this wasn't you, change your password right away, it ends every session.";
            }
            else
            {
                content.facts.emplace_back(tr ? "Kod" : "Code", text_of(values, "code"));
                content.note = tr ? "Kod " + minutes + " dakika geçerli. Bunu isteyen sen değil misin? Kodu kimseye verme ve hemen şifreni değiştir."
                                  : "The code works for " + minutes + " minutes. Not you? Give the code to nobody and change your password right away.";
            }
        }
        else if (template_name == ansekai::mail::templates::kPasswordChanged)
        {
            content.subject = tr ? "Şifren değişti" : "Your password changed";
            content.title = tr ? "Şifren değişti" : "Your password changed";
            content.lines.push_back(tr ? "Hesabının şifresi e-postana giden kodla değiştirildi, açık oturumların kapatıldı."
                                       : "The password of your account was changed with a code sent to your email, every open session was closed.");

            // Tools hold these, a new password doesn't stop them
            if (auto keys = values.find("keys"); keys != values.end() && keys->is_number_integer() && keys->get<int64_t>() > 0)
            {
                std::string count = std::to_string(keys->get<int64_t>());

                content.lines.push_back(tr ? "Oyunlarının " + count + " deploy anahtarı çalışmaya devam ediyor. Tanımadığın bir anahtar varsa oyunun ayarlarından sil."
                                           : "Deploy keys of your games that still work: " + count + ". Delete one you don't know in the settings of its game.");
            }

            content.note = tr ? "Bunu sen yapmadıysan hemen bu maile cevap yaz." : "If this wasn't you, answer this mail right away.";
            content.button = tr ? "Giriş yap" : "Sign in";
            content.link = login;
        }
        else if (template_name == ansekai::mail::templates::kEmailChanged)
        {
            content.subject = tr ? "E-postan değişti" : "Your email changed";
            content.title = content.subject;
            content.lines.push_back(tr ? "Hesabının e-postası artık " + text_of(values, "email") + ". Kodlar ve mailler bundan sonra oraya gidiyor, bu adres artık hesaba giriş açmıyor."
                                       : "The email of your account is now " + text_of(values, "email") + ". Codes and mails go there from now on, this address no longer opens the account.");
            content.note = tr ? "Bunu sen yapmadıysan hemen bu maile cevap yaz." : "If this wasn't you, answer this mail right away.";
        }
        else if (template_name == ansekai::mail::templates::kAccountExists)
        {
            bool sign_up = text_of(values, "purpose") == ansekai::auth::codes::kSignUp;

            content.subject = tr ? "Bu e-postanın zaten bir hesabı var" : "This email already has an account";
            content.title = tr ? "Hesabın zaten var" : "You already have an account";
            content.lines.push_back(sign_up ? (tr ? "Bu adresle bir kayıt başlatıldı, ama bu e-postanın zaten bir Ansekai hesabı var. Kod gerekmiyor: giriş yap, şifreni hatırlamıyorsan sıfırla."
                                                  : "Someone started a sign up with this address, but it already has an Ansekai account. No code is needed: sign in, or reset the password if you forgot it.")
                                            : (tr ? "Başka bir hesap bu adrese taşınmak istedi, ama bu e-postanın zaten bir Ansekai hesabı var. Bir adres tek bir hesaba ait olabilir."
                                                  : "Another account asked to move to this address, but it already has an Ansekai account. An address belongs to one account."));
            content.note = tr ? "Bunu sen yapmadıysan bu maili görmezden gel, hesabında bir şey değişmedi." : "If this wasn't you, ignore this mail, nothing changed on your account.";
            content.button = tr ? "Giriş yap" : "Sign in";
            content.link = login;
        }
        else if (template_name == ansekai::mail::templates::kPreRegistered)
        {
            content.subject = tr ? "Ön kaydını aldık" : "We got your pre-registration";
            content.title = tr ? "Listedesin" : "You're on the list";
            content.lines.push_back(tr ? "Ön kaydını aldık. Admin onayladığında sana yine yazacağız, sonra seçtiğin şifreyle giriş yapabilirsin."
                                       : "We got your pre-registration. We'll write again once it is approved, then sign in with the password you picked.");
        }
        else if (template_name == ansekai::mail::templates::kPreApproved)
        {
            content.subject = tr ? "Ön kaydın onaylandı" : "Your pre-registration was approved";
            content.title = tr ? "İçeridesin!" : "You're in!";
            content.lines.push_back(tr ? "Ön kaydın onaylandı ve hesabın açıldı. Kayıtta seçtiğin şifreyle giriş yapabilirsin."
                                       : "Your pre-registration was approved and your account is open. Sign in with the password you picked.");
            content.button = tr ? "Giriş yap" : "Sign in";
            content.link = login;
        }
        else if (template_name == ansekai::mail::templates::kPreRejected)
        {
            content.subject = tr ? "Ön kaydın hakkında" : "About your pre-registration";
            content.title = tr ? "Bu sefer olmadı" : "Not this time";
            content.lines.push_back(tr ? "Üzgünüz, ön kaydın şu an için onaylanmadı." : "We're sorry, your pre-registration wasn't approved for now.");
        }
        else if (template_name == ansekai::mail::templates::kGameCreated)
        {
            content.subject = tr ? game + " oluşturuldu" : game + " is ready";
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
        else if (template_name == ansekai::mail::templates::kGameDeleted)
        {
            content.subject = tr ? game + " silindi" : game + " was deleted";
            content.title = game;
            content.lines.push_back(tr ? "Oyun silindi. Oyuncuları giriş yapamaz ve döngüleri durdu." : "The game was deleted. Its players can't sign in and its loops stopped.");
            content.facts = {{tr ? "Tamamen silinir" : "Gone for good on", text_of(values, "purge")}};
            content.note = tr ? "O güne kadar oyuncular, kayıtlar ve dosyalar saklanır. Bunu sen yapmadıysan hemen bu maile cevap yaz."
                              : "Players, saves and files are kept until then. If this wasn't you, answer this mail right away.";
        }
        else if (template_name == ansekai::mail::templates::kSecurityChanged)
        {
            std::string change;

            if (text_of(values, "change") == "deploy_key")
            {
                std::string action = text_of(values, "action");
                std::string scopes;

                for (const auto &scope : values.value("scopes", json::array()))
                {
                    scopes += (scopes.empty() ? "" : ", ") + (scope.is_string() ? scope.get<std::string>() : "");
                }

                content.facts = {{tr ? "Anahtar" : "Key", text_of(values, "key")}, {tr ? "Yetkiler" : "Scopes", scopes}};
                change = action == "created"  ? (tr ? "Yeni bir deploy anahtarı oluşturuldu." : "A new deploy key was made.")
                         : action == "scopes" ? (tr ? "Bir deploy anahtarının yetkileri değişti." : "The scopes of a deploy key changed.")
                                              : (tr ? "Bir deploy anahtarı silindi, artık çalışmıyor." : "A deploy key was deleted, it works no more.");
            }
            else if (text_of(values, "change") == "mail_account")
            {
                std::string action = text_of(values, "action");

                change = action == "deleted" ? (tr ? "Oyuna bağlı bir mail hesabı silindi." : "A mail account of the game was removed.")
                         : action == "main"  ? (tr ? "Oyuncuların kodlarını gönderen mail hesabı değişti." : "Another mail account sends the codes of players now.")
                                             : (tr ? "Oyuna bağlı bir mail hesabı kaydedildi." : "A mail account of the game was saved.");

                if (!text_of(values, "address").empty())
                {
                    content.facts = {{tr ? "Adres" : "Address", text_of(values, "address")}};
                }
            }
            else if (text_of(values, "change") == "auth_method")
            {
                std::string method = text_of(values, "method");
                bool on = values.value("enabled", false);
                std::string label = method == "email_password" ? (tr ? "E-posta ve şifre" : "Email and password") : method == "guest" ? (tr ? "Misafir" : "Guest") : method == "google" ? "Google" : method;

                content.facts = {{tr ? "Giriş yöntemi" : "Sign in method", label}, {tr ? "Durum" : "Now", on ? (tr ? "Açık" : "On") : (tr ? "Kapalı" : "Off")}};
                change = tr ? label + " giriş yöntemi " + (on ? "açıldı." : "kapatıldı.") : "The sign in method " + label + " was turned " + (on ? "on." : "off.");
            }
            else if (text_of(values, "change") == "google_clients")
            {
                std::string clients;

                for (const auto &client : values.value("clientIds", json::array()))
                {
                    clients += (clients.empty() ? "" : ", ") + (client.is_string() ? client.get<std::string>() : "");
                }

                content.facts = {{tr ? "Client ID'ler" : "Client IDs", clients.empty() ? (tr ? "Yok" : "None") : clients}};
                change = tr ? "Google girişinin kabul ettiği client ID'ler değişti." : "The client IDs that Google sign in accepts changed.";
            }
            else if (text_of(values, "change") == "guest_cleanup")
            {
                int days = values.value("days", 0);

                content.facts = {{tr ? "Silinme" : "Deleted after", days == 0 ? (tr ? "Kapalı" : "Off") : std::to_string(days) + (tr ? " gün görünmeyince" : " days unseen")}};
                change = tr ? "Misafir temizliği değişti." : "The guest cleanup changed.";
            }
            else
            {
                int days = values.value("days", 0);

                content.facts = {{tr ? "Token türü" : "Token type", text_of(values, "type")},
                                 {tr ? "Geçerlilik" : "Lasts", days == 0 ? (tr ? "Süresiz" : "Forever") : std::to_string(days) + (tr ? " gün" : " days")}};
                change = tr ? "Oyuncu token ayarları değişti." : "The token settings of players changed.";
            }

            content.subject = tr ? game + " için güvenlik ayarı değişti" : "A security setting of " + game + " changed";
            content.title = tr ? "Bir güvenlik ayarı değişti" : "A security setting changed";
            content.lines.push_back(change);
            content.facts.insert(content.facts.begin(), {tr ? "Oyun" : "Game", game});
            content.note = tr ? "Bu değişikliği sen yapmadıysan hemen kontrol et." : "If you didn't make this change, check it right away.";
            content.button = tr ? "Oyunu aç" : "Open the game";
            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kPlanChanged)
        {
            std::string plan = text_of(values, "plan");

            content.subject = tr ? "Planın değişti" : "Your plan changed";
            content.title = tr ? "Yeni planın " + plan : "Your plan is now " + plan;
            content.lines.push_back(tr ? "Bütün oyunların yeni limitleri hemen kullanıyor." : "Every game of yours uses its limits right away.");
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kJamEnding)
        {
            std::string jam = text_of(values, "jam");
            std::string date = text_of(values, "date");
            std::string game = text_of(values, "game");

            content.subject = tr ? jam + " bitiyor" : jam + " ends soon";
            content.title = tr ? jam + " için verdiklerimiz bitiyor" : "What " + jam + " gave you ends soon";

            // Whoever never put a game into the place of the jam loses nothing
            if (game.empty())
            {
                content.lines.push_back(tr ? "Bu jam'in verdiği fazladan oyun hakkı o gün biter. Oyunların olduğu gibi kalır." : "The place this jam gave you for one more game ends that day. Your games stay as they are.");
            }
            else
            {
                content.lines.push_back(tr ? "O günden sonra " + game + " planındaki oyunlardan biri sayılır ve planının limitleriyle devam eder: fazla loop'ları durur, odaları planının hızında açılır."
                                           : "After that day " + game + " counts as a game of your plan and goes on with its limits: loops above them stop, and its rooms open at the speed of your plan.");
                content.lines.push_back(tr ? "Hiçbir şey silinmez. Planında bütün oyunlarına yer yoksa en eskileri açık kalır, diğerleri durur. Hangisinin açık kalacağını sen seçersin."
                                           : "Nothing is deleted. If your plan has no room for all your games, the oldest ones stay open and the others stop. You pick which ones stay open.");
            }

            content.facts = {{"Game jam", jam}, {tr ? "Bitiş" : "Ends", date}};

            if (!game.empty())
            {
                content.facts.insert(content.facts.begin() + 1, {tr ? "Oyun" : "Game", game});
            }

            content.button = tr ? "Planları gör" : "See the plans";
            content.link = dashboard + "/plans";
        }
        else if (template_name == ansekai::mail::templates::kJamGift)
        {
            std::string jam = text_of(values, "jam");
            std::string plan = text_of(values, "plan");
            std::string amount = text_of(values, "amount");
            std::string until = text_of(values, "until");
            int months = values.value("months", 0);

            content.subject = tr ? jam + " için hediyen var" : "A gift for " + jam;

            if (plan.empty())
            {
                content.title = tr ? "Bakiyene " + amount + " eklendi" : amount + " was added to your balance";
                content.lines.push_back(tr ? "Bu, " + jam + " katılımcılarına bizden. Bakiyene " + amount + " ekledik, senden ücret alınmadı."
                                           : "This one is from us, for the people of " + jam + ". We added " + amount + " to your balance and you pay nothing for it.");
                content.lines.push_back(tr ? "Planının üstündeki kullanımı öder ve harcanana kadar durur. Paraya çevrilemez."
                                           : "It pays for use above your plan and stays there until it is spent. It can't be paid out.");
                content.facts = {{"Game jam", jam}, {tr ? "Hediye" : "Gift", amount}, {tr ? "Süre" : "Lasts", tr ? "Harcanana kadar" : "Until it is spent"}};
                content.button = tr ? "Bakiyeye git" : "Open the balance";
                content.link = dashboard + "/balance";
            }
            else
            {
                std::string length = std::to_string(months) + (tr ? " ay" : months == 1 ? " month" : " months");

                content.title = tr ? length + "lık " + plan + " hediyen" : length + " of " + plan + " for you";
                content.lines.push_back(tr ? "Bu, " + jam + " katılımcılarına bizden: hesabın " + until + " tarihine kadar ücretsiz " + plan + "."
                                           : "This one is from us, for the people of " + jam + ": your account has " + plan + " until " + until + ", for free.");
                content.lines.push_back(tr ? "O gün kendiliğinden biter ve senden ücret alınmaz. Hesabın sonra hediyesiz planına döner. O planda bütün oyunlarına yer yoksa hangisinin açık kalacağını sen seçersin, hiçbir şey silinmez."
                                           : "It ends that day by itself and nothing is charged. Then your account goes back to the plan it has without the gift. If that one has no room for all your games, you pick which ones stay open, and nothing is deleted.");
                content.facts = {{"Game jam", jam}, {tr ? "Hediye" : "Gift", plan + ", " + length}, {tr ? "Bitiş" : "Until", until}};
                content.button = tr ? "Panele git" : "Open the panel";
                content.link = dashboard;
            }
        }
        else if (template_name == ansekai::mail::templates::kPlanRequested)
        {
            std::string plan = text_of(values, "plan");

            content.subject = tr ? "Yeni plan başvurusu: " + plan : "New plan request: " + plan;
            content.title = content.subject;
            content.lines.push_back(tr ? "Bir hesap ödeme yapmadan plan istedi. Başvuruyu admin panelinde Plan başvuruları sayfasında onaylayabilir ya da reddedebilirsin."
                                       : "An account asked for a plan without paying. Approve or reject it on the Plan requests page of the admin side.");
            content.facts = {{tr ? "Hesap" : "Account", text_of(values, "account")}, {tr ? "Tür" : "Kind", text_of(values, "kind")}, {"Plan", plan}};
        }
        else if (template_name == ansekai::mail::templates::kTesterInvited)
        {
            // To somebody who may have no account here and asked for nothing. No word in it is of the developer
            content.lines.front() = tr ? "Merhaba," : "Hello,";
            content.subject = tr ? "Bir oyunun maillerini denemen isteniyor" : "Somebody asks you to try the mails of a game";
            content.title = tr ? "Deneme maillerini almak ister misin?" : "Do you want to get test mails?";
            content.lines.push_back(tr ? "Hesabı " + text_of(values, "account") + " olan geliştirici, oyununun oyunculara göndereceği mailleri sana deneyerek görmek istiyor."
                                       : "The developer with the account " + text_of(values, "account") + " wants to see how the mails of a game look by sending tests to you.");
            content.lines.push_back(tr ? "Kabul edersen günde en çok 5 deneme maili gelir ve istediğin an durdurursun. Kişiyi tanımıyorsan bu maili silmen yeterli, onayın olmadan hiçbir şey gelmez."
                                       : "If you agree you get at most 5 of them a day, and you can stop them whenever you like. If you don't know who that is, delete this mail: nothing comes without your yes.");
            content.button = tr ? "Bak ve karar ver" : "Look and decide";
            content.link = text_of(values, "link");
            content.why = tr ? "Bu maili, adresini yazan bir geliştirici olduğu için aldın." : "You get this mail because a developer typed your address.";
        }
        else if (template_name == ansekai::mail::templates::kMailLimitRequested)
        {
            content.subject = tr ? "Daha çok mail isteyen bir hesap var" : "An account asks for more mails a day";
            content.title = content.subject;
            content.lines.push_back(tr ? "Ne için istediğini admin panelinin Mail sayfasında görür, onaylar ya da reddedersin." : "What it is for stands on the page Mail of the admin side, where you approve or reject it.");
            content.facts = {{tr ? "Hesap" : "Account", text_of(values, "account")}, {tr ? "Günlük mail" : "Mails a day", text_of(values, "wanted")}};
        }
        else if (template_name == ansekai::mail::templates::kMailLimitDecided)
        {
            std::string granted = text_of(values, "granted");

            content.subject = granted.empty() ? (tr ? "Mail sınırın hakkında" : "About your mail limit") : (tr ? "Mail sınırın yükseldi" : "You can send more mails now");
            content.title = content.subject;
            content.lines.push_back(granted.empty() ? (tr ? "Üzgünüz, daha yüksek bir sınırı şu an onaylayamadık. Ansekai adresin eskisi gibi çalışıyor, kendi mail hesabını da istediğin an bağlayabilirsin."
                                                          : "We're sorry, we couldn't approve a higher limit for now. Your Ansekai address works like before, and you can connect a mail account of your own at any time.")
                                                    : (tr ? "Ansekai adreslerinden artık günde " + granted + " mail gönderebilirsin, bütün oyunların için toplam. Dörtte biri oyuncularının kodlarına ayrılır."
                                                          : "Your Ansekai addresses can send " + granted + " mails a day now, for all of your games together. A quarter of them is kept for the codes of your players."));
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kReadyMailStopped)
        {
            std::string why = text_of(values, "why");
            bool all = text_of(values, "level") == "all";

            content.subject = tr ? "Ansekai adresinden giden mailler durdu" : "Mails from your Ansekai address are stopped";
            content.title = content.subject;
            content.lines.push_back(why == "bounces"      ? (tr ? "Son günlerde gönderdiğin maillerin çok fazlası geri döndü. Var olmayan adreslere giden mailler, bu adresleri kullanan herkesin maillerini spam'e düşürür."
                                                                : "Too many of the mails you sent in the last days came back. Mails to addresses that don't exist send the mails of everybody who uses these addresses to spam.")
                                    : why == "complaints" ? (tr ? "Son günlerde birkaç oyuncu maillerini spam olarak işaretledi." : "Some players marked your mails as spam in the last days.")
                                    : why == "amazon"     ? (tr ? "Mailleri taşıyan Amazon, çok fazla mail geri döndüğü ya da spam sayıldığı için gönderimini durdurdu." : "Amazon, which carries the mails, stopped them because too many came back or were marked as spam.")
                                                          : (tr ? "Yöneticimiz gönderimini durdurdu." : "Our admin stopped them."));
            content.lines.push_back(all ? (tr ? "Şifre ve doğrulama kodları da bu adresten gitmiyor. Kendi mail hesabını bağlarsan kodlar oradan gider." : "Codes for passwords and emails don't go from this address either. Connect a mail account of your own and they go from there.")
                                        : (tr ? "Şifre ve doğrulama kodları gitmeye devam ediyor, sadece kodunun gönderdiği mailler bekliyor." : "Codes for passwords and emails go on, only the mails of your code wait."));
            content.lines.push_back(tr ? "Ne olduğunu düzeltince bu maile yaz, birlikte bakalım." : "Once you know what happened and changed it, answer this mail and we look at it together.");
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kPlanRequestRejected)
        {
            content.subject = tr ? "Plan başvurun hakkında" : "About your plan request";
            content.title = tr ? "Bu sefer olmadı" : "Not this time";
            content.lines.push_back(tr ? "Üzgünüz, " + text_of(values, "plan") + " başvurun şu an için onaylanmadı. Hesabın ve oyunların olduğu gibi duruyor."
                                       : "We're sorry, your request for " + text_of(values, "plan") + " wasn't approved for now. Your account and games stay as they are.");
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kAccountHeld)
        {
            bool banned = text_of(values, "status") == "banned";
            std::string until = text_of(values, "until");
            std::string reason = text_of(values, "reason");

            content.subject = tr ? "Hesabın hakkında" : "About your account";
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
        else if (template_name == ansekai::mail::templates::kAccountReleased)
        {
            content.subject = tr ? "Hesabın yeniden açıldı" : "Your account is open again";
            content.title = tr ? "Tekrar hoş geldin" : "Welcome back";
            content.lines.push_back(tr ? "Hesabın yeniden açıldı, oyunların çalışıyor." : "Your account is open again and your games run.");
            content.button = tr ? "Panele git" : "Open the panel";
            content.link = dashboard;
        }
        else if (template_name == ansekai::mail::templates::kNotice)
        {
            content.subject = text_of(values, "title");
            content.title = content.subject;
            content.lines.push_back(text_of(values, "text"));
            content.button = tr ? "Bakiyeye git" : "Open the balance";
            content.link = dashboard + "/balance";
            content.note = tr ? "Hangi bildirimlerin geleceği Bakiye sayfasında." : "What you hear of is set on the Balance page.";
        }
        else
        {
            content.subject = template_name;
            content.title = template_name;
        }

        return content;
    }

    // The name of the site on top and the text under it, nothing between them
    // Tables and inline styles, mail apps ignore most of CSS, the fonts of the site come where the app allows them
    std::string html_of(const Content &content, bool tr, const std::string &site, const std::string &reply_to, bool logo)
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

        std::string mark = !logo ? "" : "<td style=\"vertical-align:middle;padding-right:9px\"><img src=\"cid:logo@ansekai\" width=\"28\" height=\"28\" alt=\"\" style=\"display:block;border:0\"></td>";

        std::string footer = !content.why.empty() ? content.why : tr ? "Bu maili Ansekai hesabınla ilgili olduğu için aldın." : "You get this mail because it is about your Ansekai account.";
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
               "<tr><td style=\"padding:0 6px 16px;border-bottom:1px solid rgba(23,21,31,0.1)\"><table role=\"presentation\" cellpadding=\"0\" cellspacing=\"0\"><tr>" +
               mark + "<td style=\"vertical-align:middle;font-family:" + display_font + ";font-size:22px;font-weight:600;color:#17151f\">Ansekai</td>"
               "</tr></table></td></tr>"
               "<tr><td>"
               "<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\"><tr><td style=\"padding:22px 6px 8px\">" +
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
            std::ifstream file(std::string(ANSEKAI_SOURCE_DIR "/mail/") + name + ".png", std::ios::binary);

            found = pictures.emplace(name, std::string(std::istreambuf_iterator<char>(file), {})).first;
        }

        return found->second;
    }

    std::string attachment(const std::string &boundary, const std::string &name)
    {
        return "--" + boundary + "\r\nContent-Type: image/png; name=\"" + name + ".png\"\r\nContent-Transfer-Encoding: base64\r\nContent-ID: <" + name +
               "@ansekai>\r\nContent-Disposition: inline; filename=\"" + name + ".png\"\r\n\r\n" + wrapped(base64(picture(name)));
    }

    std::string message_of(const ansekai::core::Config &config, const std::string &to, const std::string &template_name, const Content &content, bool tr)
    {
        std::string boundary = "ansekai-" + ansekai::auth::random_token(12);
        std::string from = address_of(config.mail_from);
        std::string domain = from.substr(from.find('@') + 1);
        std::time_t now = std::time(nullptr);
        std::tm utc{};
        char date[64];

        gmtime_r(&now, &utc);
        std::strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S +0000", &utc);

        std::string message = std::string("Date: ") + date + "\r\n" + "From: " + mailbox_header(config.mail_from) + "\r\n" + "To: <" + to + ">\r\n" +
                              (config.mail_reply_to.empty() ? "" : "Reply-To: " + mailbox_header(config.mail_reply_to) + "\r\n") + "Subject: " + header_text(content.subject) +
                              "\r\n" + "Message-ID: <" + ansekai::auth::random_token(16) + "@" + domain + ">\r\n" + "X-Ansekai-Mail: " + template_name + "\r\n" + "MIME-Version: 1.0\r\n" +
                              "Content-Type: multipart/alternative; boundary=\"" + boundary + "\"\r\n\r\n";

        message += "--" + boundary + "\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" + wrapped(base64(plain_of(content)));
        // The HTML and its pictures belong together, a mail app that only reads text skips all of them
        std::string related = "ansekai-" + ansekai::auth::random_token(12);
        bool logo = !picture("logo").empty();

        message += "--" + boundary + "\r\nContent-Type: multipart/related; boundary=\"" + related + "\"\r\n\r\n";
        message += "--" + related + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" +
                   wrapped(base64(html_of(content, tr, config.public_url, address_of(config.mail_reply_to), logo)));
        message += logo ? attachment(related, "logo") : "";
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
    std::optional<std::string> deliver(const ansekai::core::Config &config, const std::string &to, const std::string &message)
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

    std::optional<ansekai::core::Config> current()
    {
        std::scoped_lock lock(mutex);

        return server;
    }

    // Send a few of the mails that wait, false when there was none. Other senders skip what this one took
    bool send_waiting(Database &database, const ansekai::core::Config &config, bool oldest)
    {
        std::string address = config.public_url;
        auto taken = database.query(std::format("UPDATE mail_outbox SET next_at = now() + interval '{} minutes' WHERE id IN (SELECT id FROM mail_outbox WHERE sent_at IS NULL "
                                                "AND next_at <= now() AND (expires_at IS NULL OR expires_at > now()) ORDER BY {} LIMIT {} FOR UPDATE SKIP LOCKED) "
                                                "RETURNING id, to_address, template, language, values::text, attempts",
                                                kClaimMinutes, oldest ? "id" : "priority, id", kBatch));

        for (const auto &row : taken)
        {
            json values = ansekai::core::parse_json(*row[4]);
            bool tr = *row[3] == "tr";
            std::optional<std::string> failed;

            // One mail that can't be written stays alone, the others of the batch go out
            try
            {
                Content content = content_of(*row[2], *row[3], values.is_object() ? values : json::object(), address);

                failed = deliver(config, *row[1], message_of(config, *row[1], *row[2], content, tr));
            }
            catch (const std::exception &error)
            {
                failed = error.what();
            }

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

        return !taken.empty();
    }

    // One of the threads that send, it goes on without a pause while mails wait
    void send_all(std::stop_token stop)
    {
        std::mutex wait_mutex;
        std::condition_variable_any wake;
        std::unique_lock lock(wait_mutex);
        int batches = 0;
        bool more = false;

        while (more ? !stop.stop_requested() : !wake.wait_for(lock, stop, kRound, [] { return false; }))
        {
            auto config = current();

            more = false;

            if (!config || config->smtp_host.empty())
            {
                continue;
            }

            try
            {
                more = send_waiting(ansekai::db::thread_connection(), *config, ++batches % kOldestEvery == 0);
            }
            catch (const std::exception &error)
            {
                std::cerr << "mail failed: " << error.what() << std::endl;
            }
        }
    }
} // namespace

/**
 * Remember the mail server
 */
void ansekai::mail::configure(const core::Config &config)
{
    std::scoped_lock lock(mutex);

    server = config;
}

/**
 * Is a mail server set
 */
bool ansekai::mail::enabled()
{
    auto config = current();

    return config && !config->smtp_host.empty();
}

/**
 * Put a mail in line
 */
void ansekai::mail::send(Database &database, const std::string &to, const char *template_name, const json &values)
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
        // A code that ran out is only a riddle in the inbox, it isn't sent any more
        auto minutes = values.find("minutes");
        bool runs_out = priority_of(template_name) < 2 && minutes != values.end() && minutes->is_number_integer();

        database.query("INSERT INTO mail_outbox (to_address, template, language, values, priority, expires_at) "
                       "VALUES ($1, $2, $3, $4::jsonb, $5, now() + NULLIF($6, '')::int * interval '1 minute')",
                       {to, template_name, ansekai::site::settings()->language, values.dump(), std::to_string(priority_of(template_name)),
                        runs_out ? std::to_string(minutes->get<int>()) : ""});
    }
    catch (const std::exception &error)
    {
        std::cerr << "mail to " << to << " couldn't wait: " << error.what() << std::endl;
    }
}

/**
 * Put a mail in line for an account
 */
void ansekai::mail::send_to_user(Database &database, const std::string &user_id, const char *template_name, const json &values)
{
    auto rows = database.query("SELECT COALESCE(email, ''), display_name FROM users WHERE id = $1", {user_id});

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
std::string ansekai::mail::client_address(const http::Request &request)
{
    // The server put the visitor there already, a header is only believed from the frontend of this machine
    return request.peer;
}

/**
 * Send what waits
 */
void ansekai::mail::run(std::stop_token stop)
{
    std::vector<std::jthread> senders;

    for (int index = 0; index < kSenders; index++)
    {
        senders.emplace_back([stop] { send_all(stop); });
    }

    std::mutex wait_mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(wait_mutex);

    // What was sent long ago, what nobody took for a day and codes that ran out go
    while (!wake.wait_for(lock, stop, kCleanEvery, [] { return false; }))
    {
        try
        {
            ansekai::db::thread_connection().query(std::format("DELETE FROM mail_outbox WHERE (sent_at IS NOT NULL AND sent_at < now() - interval '{}') "
                                                               "OR (sent_at IS NULL AND (created_at < now() - interval '{}' OR expires_at < now()))",
                                                               kKeepSentFor, kGiveUpAfter));
        }
        catch (const std::exception &error)
        {
            std::cerr << "cleaning mails failed: " << error.what() << std::endl;
        }
    }
}
