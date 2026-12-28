#include "ansekai/game_mail/filling.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/template.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <ranges>

/**
 * Usings
 */
using ansekai::game_mail::html_text;
using ansekai::game_mail::Part;
using ansekai::game_mail::Template;
using ansekai::game_mail::Texts;
using ansekai::game_mail::TooLarge;
using ansekai::game_mail::Written;

/**
 * Constants
 */
constexpr std::size_t kMaxMail = 95 * 1000; // The HTML with everything: Gmail hides what comes after a little more, and the choices of the player are the last thing in it
constexpr std::ptrdiff_t kMaxLines = 400;   // Of a mail
constexpr std::size_t kMaxSubjectLetters = 200;

namespace
{
    // What this server writes below a mail. A language without words of its own gets the English ones
    struct FootWords
    {
        std::string_view language;
        std::string_view why; // {} is the name of the game
        std::string_view kind;
        std::string_view address;
    };

    constexpr std::array<FootWords, 15> kFoot = {{
        {"en", "You get this mail because you have an account in {}.", "No more mails of this kind", "No more mails from this address"},
        {"tr", "Bu mail {} oyununda hesabın olduğu için geldi.", "Bu tipte mail istemiyorum", "Bu adresten mail istemiyorum"},
        {"de", "Du bekommst diese E-Mail, weil du ein Konto in {} hast.", "Keine E-Mails dieser Art mehr", "Keine E-Mails mehr von dieser Adresse"},
        {"es", "Recibes este correo porque tienes una cuenta en {}.", "No quiero más correos de este tipo", "No quiero más correos de esta dirección"},
        {"fr", "Tu reçois cet e-mail parce que tu as un compte dans {}.", "Plus d'e-mails de ce type", "Plus d'e-mails de cette adresse"},
        {"it", "Ricevi questa e-mail perché hai un account in {}.", "Non voglio più e-mail di questo tipo", "Non voglio più e-mail da questo indirizzo"},
        {"pt", "Você recebe este e-mail porque tem uma conta em {}.", "Não quero mais e-mails deste tipo", "Não quero mais e-mails deste endereço"},
        {"nl", "Je krijgt deze e-mail omdat je een account hebt in {}.", "Geen e-mails van dit soort meer", "Geen e-mails meer van dit adres"},
        {"pl", "Dostajesz tę wiadomość, bo masz konto w {}.", "Nie chcę więcej wiadomości tego typu", "Nie chcę więcej wiadomości z tego adresu"},
        {"ru", "Ты получил это письмо, потому что у тебя есть аккаунт в {}.", "Больше не присылать письма этого типа", "Больше не присылать письма с этого адреса"},
        {"uk", "Ти отримуєш цей лист, бо маєш акаунт у {}.", "Більше не надсилати листи цього типу", "Більше не надсилати листи з цієї адреси"},
        {"ja", "{} のアカウントをお持ちのため、このメールをお送りしています。", "この種類のメールを受け取らない", "このアドレスからのメールを受け取らない"},
        {"ko", "{} 계정이 있어서 이 메일을 보내 드립니다.", "이런 종류의 메일 그만 받기", "이 주소에서 오는 메일 그만 받기"},
        {"zh", "你收到这封邮件，是因为你在 {} 有账号。", "不再接收此类邮件", "不再接收来自此地址的邮件"},
        {"ar", "تصلك هذه الرسالة لأن لديك حسابًا في {}.", "لا أريد رسائل من هذا النوع", "لا أريد رسائل من هذا العنوان"},
    }};

    std::string_view base_of(std::string_view language)
    {
        return language.substr(0, language.find('-'));
    }

    const FootWords &foot_words(std::string_view language)
    {
        auto found = std::ranges::find(kFoot, base_of(language), &FootWords::language);

        return found == kFoot.end() ? kFoot.front() : *found;
    }

    std::string why_of(const FootWords &words, const std::string &game)
    {
        std::string why(words.why);

        return why.replace(why.find("{}"), 2, ansekai::game_mail::clean_line(game, 200).value_or(""));
    }

    bool right_to_left(std::string_view language)
    {
        return std::ranges::contains(std::array<std::string_view, 4>{"ar", "he", "fa", "ur"}, base_of(language));
    }

    // A text with one empty line in a row at most, and the first letters of a text that is too long for its place
    std::string without_gaps(std::string_view text)
    {
        std::string out;
        int breaks = 0;

        for (char sign : text)
        {
            breaks = sign == '\n' ? breaks + 1 : sign == ' ' ? breaks : 0;

            if (sign != '\n' || breaks <= 2)
            {
                out += sign;
            }
        }

        return out;
    }

    std::string first_letters(std::string_view text, std::size_t most)
    {
        std::size_t at = 0;

        for (std::size_t letters = 0; at < text.size(); at++)
        {
            // The first byte of a letter in UTF-8, the ones behind it start with 10
            if ((static_cast<unsigned char>(text[at]) & 0xc0) != 0x80 && ++letters > most)
            {
                break;
            }
        }

        return std::string(text.substr(0, at));
    }

    // The fonts of a mail. An empty name is the one of the mail, and in the end the one the phone or the computer has for everything
    std::string font_style(const std::string &name, const std::string &mail)
    {
        return "font-family:" + ansekai::game_mail::fonts().at(!name.empty() ? name : !mail.empty() ? mail : "system") + ";";
    }

    // The page around the parts, in the tables mail apps understand. Only a picture from a URL is loaded, everything else travels in the mail
    std::string frame(const Template &content, const std::string &language, const std::string &rows, const std::string &below)
    {
        return std::format("<!doctype html><html lang=\"{4}\" dir=\"{5}\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><meta name=\"color-scheme\" content=\"light\">"
                           "<meta name=\"format-detection\" content=\"telephone=no,date=no,address=no,email=no,url=no\"></head>"
                           "<body style=\"margin:0;padding:0;background:{0}\"><table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" dir=\"{5}\" style=\"table-layout:fixed;background:{0}\"><tr>"
                           "<td align=\"center\" style=\"padding:32px 16px\"><table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" "
                           "style=\"table-layout:fixed;max-width:560px;background:{1};border-radius:20px\"><tr><td style=\"padding:32px\"><table role=\"presentation\" width=\"100%\" cellpadding=\"0\" "
                           "cellspacing=\"0\" style=\"table-layout:fixed\">{2}</table></td></tr></table>{3}</td></tr></table></body></html>",
                           content.background, content.card, rows, below, html_text(language), right_to_left(language) ? "rtl" : "ltr");
    }

    const std::string &words_of(const Texts &texts, const std::string &language, const std::string &first)
    {
        static const std::string none;
        auto found = texts.find(language);

        found = found == texts.end() ? texts.find(first) : found;

        return found == texts.end() ? none : found->second;
    }

    // Puts the rows of a mail together, once as HTML and once as a text
    struct Writer
    {
        const Template &content;
        const std::string &language;
        const std::map<std::string, std::string> &values;
        const std::map<std::string, std::string> &pictures;
        std::string html = {};
        std::string text = {};
        std::ptrdiff_t lines = 0;
        int qrs = 0;

        // A picture that travels in the mail has its shape already. For one from elsewhere the mail app has to cut it, not every one can
        std::pair<std::string, std::string> picture(const Part &part, int place, const std::string &words, const std::string &url)
        {
            auto inside = pictures.find(ansekai::game_mail::picture_name(part, place, part.type == Part::Type::Qr ? qrs++ : 0));
            int width = place * part.width / 100;

            if (url.empty() && inside == pictures.end())
            {
                return {"", ""};
            }

            std::string size = part.height == 0 ? "" : url.empty() ? std::format(";aspect-ratio:{}/{};object-fit:cover", width, part.height) : ";object-fit:cover";

            return {std::format("<img src=\"{}\" alt=\"{}\" width=\"{}\"{} style=\"display:inline-block;vertical-align:top;width:{}%;max-width:{}px;height:{}{};border-radius:{}px\">",
                                html_text(url.empty() ? inside->second : url), html_text(words), width, part.height == 0 || url.empty() ? "" : std::format(" height=\"{}\"", part.height), part.width, width,
                                part.height == 0 || url.empty() ? "auto" : std::to_string(part.height) + "px", size, part.corners),
                    "font-size:0;line-height:0;"};
        }

        // What stands in the cell of a part, and what its cell looks like beside the space around it
        std::pair<std::string, std::string> cell(const Part &part, int place)
        {
            std::string words = without_gaps(ansekai::game_mail::filled(words_of(part.text, language, content.language), content.parameters, values));
            std::string letters = std::format("font-size:{}px;color:{};", part.size, part.ink);
            std::string font = font_style(part.font, part.type == Part::Type::Code ? "mono" : content.font);

            lines += std::ranges::count(words, '\n');

            if (lines > kMaxLines)
            {
                throw TooLarge("a mail has too many lines");
            }

            switch (part.type)
            {
            case Part::Type::Heading:
                text += words + "\n\n";
                return {html_text(words), font + letters + "line-height:1.25;font-weight:700;"};
            case Part::Type::Text:
                text += words + "\n\n";
                return {html_text(words), font + letters + "line-height:1.55;"};
            case Part::Type::Button:
            {
                std::string url = ansekai::game_mail::filled_url(part.url, content.parameters, values);

                text += words + ": " + url + "\n\n";
                return {std::format("<a href=\"{}\" style=\"{}display:{};padding:13px 24px;border-radius:{}px;background:{};{}line-height:1.4;font-weight:600;text-align:center;text-decoration:none\">{}</a>",
                                    html_text(url), font, part.wide ? "block" : "inline-block", part.corners, part.fill, letters, html_text(words)),
                        ""};
            }
            case Part::Type::Code:
                text += words + "\n\n";
                return {std::format("<div style=\"display:{};padding:14px 22px;border-radius:{}px;background:{};{}font-weight:600;letter-spacing:2px;{}line-height:1.4;text-align:center\">{}</div>",
                                    part.wide ? "block" : "inline-block", part.corners, part.fill, font, letters, html_text(words)),
                        ""};
            case Part::Type::Image:
                text += words.empty() || !part.role.empty() ? "" : "[" + words + "]\n\n";
                return picture(part, place, words, part.url.empty() ? "" : ansekai::game_mail::filled_url(part.url, content.parameters, values));
            case Part::Type::Qr:
            {
                // Whoever can't scan it, on the phone that shows it for example, reads what is in it
                std::string holds = ansekai::game_mail::filled_qr(part.url, content.parameters, values).value_or("");

                text += holds + "\n\n";
                return picture(part, place, holds, "");
            }
            case Part::Type::Line:
                text += "---\n\n";
                return {std::format("<div style=\"height:{}px;background:{};font-size:0;line-height:0\">&nbsp;</div>", part.height, part.fill), ""};
            case Part::Type::Space:
                return {"&nbsp;", std::format("height:{0}px;font-size:0;line-height:{0}px;", part.height)};
            }

            return {"", ""};
        }

        std::string cell_html(const Part &part, int place)
        {
            auto [inside, look] = cell(part, place);
            std::string align = !right_to_left(language) || part.align == "center" ? part.align : part.align == "left" ? "right" : "left"; // Left is where a line begins

            // One long word pushes nothing out of the picture
            return std::format("<td align=\"{0}\" valign=\"top\" style=\"overflow-wrap:anywhere;word-break:break-word;{1}text-align:{0};padding:{2}px 0 {3}px\">{4}</td>", align, look, part.above, part.below,
                               inside);
        }

        void write()
        {
            for (const auto &beside : content.rows)
            {
                if (html.size() > kMaxMail || text.size() > kMaxMail)
                {
                    throw TooLarge("a mail with its values in it is too large");
                }

                if (beside.size() == 1)
                {
                    html += "<tr>" + cell_html(beside.front(), ansekai::game_mail::kInside) + "</tr>";
                    continue;
                }

                std::string cells;

                for (const Part &part : beside)
                {
                    cells += cells.empty() ? "" : std::format("<td style=\"width:{0}px;font-size:0\" width=\"{0}\">&nbsp;</td>", ansekai::game_mail::kBetween);
                    cells += cell_html(part, ansekai::game_mail::place_of(beside.size()));
                }

                html += "<tr><td style=\"padding:0\"><table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"table-layout:fixed\"><tr>" + cells + "</tr></table></td></tr>";
            }
        }
    };
} // namespace

/**
 * The fonts of mails
 */
const std::map<std::string, std::string, std::less<>> &ansekai::game_mail::fonts()
{
    // Each with the nearest one of the systems that don't have it. The panel shows the same list
    static const std::map<std::string, std::string, std::less<>> all{
        {"system", "-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Helvetica,Arial,sans-serif"},
        {"arial", "Arial,Helvetica,sans-serif"},
        {"verdana", "Verdana,Geneva,'DejaVu Sans',sans-serif"},
        {"trebuchet", "'Trebuchet MS','Lucida Grande',sans-serif"},
        {"rounded", "ui-rounded,'SF Pro Rounded','Arial Rounded MT Bold','Hiragino Maru Gothic ProN',Nunito,sans-serif"},
        {"georgia", "Georgia,'Noto Serif',serif"},
        {"times", "'Times New Roman',Times,'Noto Serif',serif"},
        {"palatino", "'Palatino Linotype',Palatino,'Book Antiqua','Noto Serif',serif"},
        {"impact", "Impact,'Avenir Next Condensed','Arial Narrow','Roboto Condensed',sans-serif-condensed,sans-serif"},
        {"comic", "'Comic Sans MS','Chalkboard SE',casual,sans-serif"},
        {"courier", "'Courier New',Courier,monospace"},
        {"mono", "Menlo,Consolas,'Roboto Mono',monospace"},
    };

    return all;
}

/**
 * A text inside of HTML
 */
std::string ansekai::game_mail::html_text(std::string_view text)
{
    std::string out;

    for (char sign : text)
    {
        switch (sign)
        {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        case '\'':
            out += "&#39;";
            break;
        case '\n':
            out += "<br>";
            break;
        default:
            out += sign;
        }
    }

    return out;
}

/**
 * What stands below a mail
 */
std::map<std::string, ansekai::game_mail::FootText> ansekai::game_mail::foot_texts(const std::string &game)
{
    std::map<std::string, FootText> texts;

    for (const FootWords &words : kFoot)
    {
        texts.emplace(words.language, FootText{why_of(words, game), std::string(words.kind), std::string(words.address)});
    }

    return texts;
}

/**
 * Write a mail from a template
 */
Written ansekai::game_mail::write_template(const Template &content, const std::string &language, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &pictures,
                                           const Footer &footer)
{
    Written mail;
    Writer writer{.content = content, .language = language, .values = values, .pictures = pictures};

    writer.write();

    // A long name in it is cut and stops no mail
    mail.subject = first_letters(clean_line(filled(words_of(content.subject, language, content.language), content.parameters, values), 100000).value_or(""), kMaxSubjectLetters);

    // Always the last thing and in letters that can be read on the color a developer picked. The first link asks about the kind, the second about the address
    const FootWords &words = foot_words(language);
    std::string why = why_of(words, footer.game);
    std::string color = letters_on(content.background);
    auto link = [&color](const std::string &to, std::string_view shown)
    {
        return std::format("<a href=\"{}\" style=\"color:{};text-decoration:underline\">{}</a>", html_text(to), color, html_text(shown));
    };

    mail.html = frame(content, language, writer.html,
                      std::format("<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"table-layout:fixed;max-width:560px\"><tr><td align=\"center\" "
                                  "style=\"overflow-wrap:anywhere;{}padding:20px 12px 0;font-size:13px;line-height:1.7;color:{}\">{}<br>{}<br>{} &nbsp; {}</td></tr></table>",
                                  font_style("", content.font), color, html_text(why), html_text(footer.address), link(footer.link, words.kind), link(footer.link + "&c=address", words.address)));

    if (mail.html.size() > kMaxMail)
    {
        throw TooLarge("a mail is too large");
    }

    mail.text = writer.text + "--\n" + why + "\n" + std::string(words.kind) + ": " + footer.link + "\n" + std::string(words.address) + ": " + footer.link + "&c=address\n";

    return mail;
}

/**
 * Write a mail with a code
 */
Written ansekai::game_mail::write_code(const Template &design, const std::map<std::string, std::string> &words, const std::string &subject, const std::string &language,
                                       const std::map<std::string, std::string> &pictures)
{
    Template filled_in = design;

    for (Part &part : filled_in.rows | std::views::join)
    {
        if (auto word = words.find(part.role); word != words.end())
        {
            part.text = {{language, word->second}};
        }

        // A picture says the name of the game to who can't see it, nobody writes a word of these mails but this server
        if (part.type == Part::Type::Image)
        {
            part.role = "picture";
            part.text = {{language, words.at("game")}};
        }
    }

    // Nobody turns these off, a player asked for each of them
    const std::map<std::string, std::string> nothing;
    Writer writer{.content = filled_in, .language = language, .values = nothing, .pictures = pictures};

    writer.write();

    return {.subject = subject, .text = writer.text, .html = frame(filled_in, language, writer.html, "")};
}
