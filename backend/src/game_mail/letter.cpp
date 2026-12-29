#include "ansekai/game_mail/letter.hpp"

#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/template.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <ctime>
#include <stdexcept>

/**
 * Usings
 */
using ansekai::game_mail::Letter;

/**
 * Constants
 */
constexpr std::size_t kLine = 76;
constexpr std::size_t kMaxSubject = 200;
constexpr std::size_t kMaxText = 300000;
constexpr std::size_t kMaxName = 60;

namespace
{
    // Base64 in lines: nothing of a text can be a line of the mail, a dot that ends it or longer than a server takes
    std::string body_of(const std::string &text)
    {
        std::string encoded(4 * ((text.size() + 2) / 3) + 1, '\0');
        int size = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(encoded.data()), reinterpret_cast<const unsigned char *>(text.data()), static_cast<int>(text.size()));
        std::string lines;

        encoded.resize(static_cast<std::size_t>(size));

        for (std::size_t start = 0; start < encoded.size(); start += kLine)
        {
            lines += encoded.substr(start, kLine) + "\r\n";
        }

        return lines;
    }

    std::string date_of(std::time_t now)
    {
        std::tm utc{};
        char date[64];

        gmtime_r(&now, &utc);
        std::strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S +0000", &utc);

        return date;
    }
} // namespace

/**
 * Write a mail
 */
std::string ansekai::game_mail::write_letter(const Letter &letter)
{
    // Checked when it was saved and once more here: a row that came into the database another way writes no mail
    auto subject = clean_line(letter.subject, kMaxSubject);
    auto text = clean_text(letter.text, kMaxText);
    auto name = clean_name(letter.sender_name, kMaxName);
    bool token = !letter.token.empty() && std::ranges::all_of(letter.token, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9'); });

    if (!strict_address(letter.from) || !strict_address(letter.to) || !subject || !text || !name || !token)
    {
        throw std::runtime_error("a part of a mail isn't in its form");
    }

    // The name stands in quotes, a comma or a dot in it is no border then
    std::string plain_name = header_words(*name);
    std::string sender = name->empty() ? "" : plain_name.starts_with("=?") ? plain_name + " " : "\"" + plain_name + "\" ";

    std::string mail = "Date: " + date_of(std::time(nullptr)) + "\r\nFrom: " + sender + "<" + letter.from + ">\r\nTo: <" + letter.to + ">\r\nSubject: " + header_words(*subject) +
                       "\r\nMessage-ID: <" + letter.token + letter.from.substr(letter.from.find('@')) + ">\r\nAuto-Submitted: auto-generated\r\n";

    constexpr auto kHeaders = std::to_array<std::string_view>({"List-Unsubscribe", "List-Unsubscribe-Post", "Reply-To"});

    for (const auto &[field, value] : letter.headers)
    {
        // A mail from an address of ours came from another server in its parts: one more line in a header would be a header of its own
        if (!std::ranges::contains(kHeaders, std::string_view(field)) || std::ranges::any_of(value, [](unsigned char sign) { return sign < 0x20 || sign > 0x7e; }))
        {
            throw std::runtime_error("a header of a mail isn't in its form");
        }

        mail += field + ": " + value + "\r\n";
    }

    // The text beside an HTML was put together from clean parts by page.cpp. It stays as it is: another cleaning would take out the marks that keep a name
    // of a player from turning into a link
    const std::string &shown = letter.html.empty() ? *text : letter.text;
    constexpr std::string_view kText = "Content-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";

    mail += "MIME-Version: 1.0\r\n";

    if (letter.html.empty())
    {
        return mail + std::string(kText) + body_of(shown);
    }

    // Every part is base64, so none of them can hold a border
    std::string outer = "=_a_" + letter.token;
    std::string inner = "=_b_" + letter.token;
    std::string html = "Content-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" + body_of(letter.html);

    mail += "Content-Type: multipart/alternative; boundary=\"" + outer + "\"\r\n\r\n--" + outer + "\r\n" + std::string(kText) + body_of(shown) + "--" + outer + "\r\n";

    if (letter.pictures.empty())
    {
        return mail + html + "--" + outer + "--\r\n";
    }

    mail += "Content-Type: multipart/related; type=\"text/html\"; boundary=\"" + inner + "\"\r\n\r\n--" + inner + "\r\n" + html;

    for (const auto &[id, data] : letter.pictures)
    {
        mail += "--" + inner + "\r\nContent-Type: image/png\r\nContent-Transfer-Encoding: base64\r\nContent-ID: <" + id + ">\r\nContent-Disposition: inline\r\n\r\n" + body_of(data);
    }

    return mail + "--" + inner + "--\r\n--" + outer + "--\r\n";
}

/**
 * The words of a mail with a code
 */
ansekai::game_mail::CodeWords ansekai::game_mail::code_words(const std::string &type, const std::string &game, const std::string &code, bool tr)
{
    if (code.size() != 8)
    {
        throw std::runtime_error("a mail without its code");
    }

    // The name of the game says which one it is about, whoever plays several has several such mails. The code isn't in the subject: a locked phone shows that
    std::string subject = type == "reset"    ? (tr ? "Yeni şifren için kod" : "Your code for a new password")
                          : type == "verify" ? (tr ? "Mail adresini doğrula" : "Confirm your email")
                          : type == "change" ? (tr ? "Yeni mail adresini doğrula" : "Confirm your new email")
                                             : (tr ? "Mail adresin değiştiriliyor" : "Your email is about to change");
    std::string what = type == "reset"    ? (tr ? "Yeni bir şifre belirlemek için bu kodu oyuna yaz:" : "Type this code into the game to set a new password:")
                       : type == "verify" ? (tr ? "Bu adresin senin olduğunu göstermek için bu kodu oyuna yaz:" : "Type this code into the game to show that this address is yours:")
                       : type == "change" ? (tr ? "Hesabını bu adrese taşımak için bu kodu oyuna yaz:" : "Type this code into the game to move your account to this address:")
                                          : (tr ? "Hesabını başka bir mail adresine taşımak için bu kodu da oyuna yaz:" : "Type this code into the game too to move your account to another email:");
    std::string not_you = type == "move" ? (tr ? "Bunu sen istemediysen kodu kimseye verme ve şifreni değiştir: biri hesabına girmiş olabilir."
                                               : "If you didn't ask for this, give the code to nobody and change your password: somebody may be in your account.")
                                         : (tr ? "Bunu sen istemediysen bir şey yapman gerekmez. Kodu kimseye verme." : "If you didn't ask for this, there is nothing to do. Give the code to nobody.");

    return {.subject = game + ": " + subject,
            .words = {{"what", what}, {"code", code.substr(0, 4) + " " + code.substr(4)}, {"life", tr ? "Kod 30 dakika geçerli." : "The code works for 30 minutes."}, {"not_you", not_you}, {"game", game}}};
}

/**
 * The mail with a code
 */
Letter ansekai::game_mail::code_letter(const std::string &type, const std::string &from, const std::string &sender_name, const std::string &to, const std::string &game, const std::string &code, bool tr,
                                       const Template &design, const std::map<std::string, std::string> &names, bool to_stranger)
{
    CodeWords words = code_words(type, game, code, tr);

    // Whoever typed the address may have typed the one of somebody else, and the name of a game is a text of its developer
    if (to_stranger)
    {
        words.subject = words.subject.substr(game.size() + 2);
    }

    Written written = write_code(design, words.words, words.subject, tr ? "tr" : "en", names);

    return {.from = from, .sender_name = sender_name, .to = to, .subject = std::move(words.subject), .text = std::move(written.text), .html = std::move(written.html),
            .pictures = {}, .token = "", .headers = {}};
}

/**
 * The mail of a test
 */
Letter ansekai::game_mail::test_letter(const std::string &from, const std::string &sender_name, const std::string &to, const std::string &game, bool tr)
{
    Letter letter{.from = from, .sender_name = sender_name, .to = to, .subject = "", .text = "", .html = "", .pictures = {}, .token = "", .headers = {}};

    letter.subject = tr ? "Mail adresin çalışıyor" : "Your mail address works";
    letter.text = tr ? "Bu bir deneme. " + from + " artık " + game + " oyununun maillerini gönderebilir.\n\nGönderen olarak " + from +
                           " görmüyorsan sağlayıcın adresi değiştiriyor: orada bu adresi doğrula.\n"
                     : "This is a test. " + from + " can send the mails of " + game + " from now on.\n\nIf you see another sender than " + from +
                           ", your provider replaces it: verify this address there.\n";

    return letter;
}
