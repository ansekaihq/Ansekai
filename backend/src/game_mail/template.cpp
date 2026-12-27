#include "ansekai/game_mail/template.hpp"

#include "ansekai/core/ids.hpp"
#include "ansekai/game_mail/forms.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <utility>

/**
 * Usings
 */
using ansekai::game_mail::Parameter;
using ansekai::game_mail::ParameterKind;
using ansekai::game_mail::Part;
using ansekai::game_mail::Picture;
using ansekai::game_mail::Template;
using ansekai::game_mail::Written;
using ansekai::game_mail::html_text;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxSubject = 150;
constexpr std::size_t kMaxHeading = 150;
constexpr std::size_t kMaxText = 5000;
constexpr std::size_t kMaxLabel = 60;
constexpr std::size_t kMaxCode = 100;
constexpr std::size_t kMaxAlt = 150;
constexpr std::size_t kMaxUrl = 500;
constexpr std::size_t kMaxParts = 30;
constexpr std::size_t kMaxParameters = 20;
constexpr std::size_t kMaxImages = 3;
constexpr std::size_t kMaxValue = 2000;
constexpr std::size_t kMaxValues = 16 * 1000; // All of a mail together, in bytes: thousands of mails can wait
constexpr std::size_t kMaxTexts = 64 * 1000;  // All texts of a template, in bytes
constexpr std::size_t kMaxFilled = 60 * 1000; // One part with its values in it
constexpr std::size_t kMaxMail = 95 * 1000;   // The HTML with everything: Gmail hides what comes after a little more, and the choices of the player are the last thing in it
constexpr std::ptrdiff_t kMaxLines = 400;     // Of a mail
constexpr std::size_t kMaxSubjectLetters = 200;
constexpr std::ptrdiff_t kPhoneDigits = 6;    // From here on a mail app may take digits for a number to call
constexpr int kMaxPictureSide = 1200;
constexpr std::string_view kBreak = "\xe2\x80\x8b"; // Nobody sees it, and a mail app that looks for addresses in a text stops there

namespace
{
    constexpr std::array<std::pair<std::string_view, Part::Type>, 7> kTypes = {{{"heading", Part::Type::Heading},
                                                                               {"text", Part::Type::Text},
                                                                               {"button", Part::Type::Button},
                                                                               {"code", Part::Type::Code},
                                                                               {"image", Part::Type::Image},
                                                                               {"line", Part::Type::Line},
                                                                               {"space", Part::Type::Space}}};
    constexpr std::array<std::pair<std::string_view, ParameterKind>, 3> kKinds = {{{"text", ParameterKind::Text}, {"player", ParameterKind::Player}, {"link", ParameterKind::Link}}};

    bool valid_name(std::string_view name)
    {
        return !name.empty() && name.size() <= 40 && ((name.front() >= 'a' && name.front() <= 'z')) &&
               std::ranges::all_of(name, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9') || sign == '_'; });
    }

    bool valid_color(std::string_view color)
    {
        return color.size() == 7 && color[0] == '#' && std::ranges::all_of(color.substr(1), [](char sign) { return (sign >= '0' && sign <= '9') || (sign >= 'a' && sign <= 'f'); });
    }

    // Only these fields and only texts in them. A field that isn't known is refused and not left out: whoever sent it thinks that it does something
    bool only_texts(const json &object, std::initializer_list<std::string_view> names)
    {
        return object.is_object() && std::ranges::all_of(object.items(), [&names](const auto &field) { return std::ranges::contains(names, std::string_view(field.key())) && field.value().is_string(); });
    }

    std::string text_of(const json &object, const char *name)
    {
        auto field = object.find(name);

        return field != object.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // Walk through a text with names in braces, "Hi {player}". What isn't the name of a parameter is a text like any other
    template <typename Text, typename Name> void each_piece(std::string_view text, const std::vector<Parameter> &parameters, Text plain, Name named)
    {
        for (std::size_t at = 0; at < text.size();)
        {
            std::size_t open = text.find('{', at);
            std::size_t close = open == std::string_view::npos ? open : text.find('}', open);

            if (close == std::string_view::npos)
            {
                plain(text.substr(at));
                return;
            }

            std::string_view name = text.substr(open + 1, close - open - 1);
            auto parameter = std::ranges::find(parameters, name, &Parameter::name);

            if (parameter == parameters.end())
            {
                plain(text.substr(at, open + 1 - at));
                at = open + 1;
                continue;
            }

            plain(text.substr(at, open - at));
            named(*parameter);
            at = close + 1;
        }
    }

    // An address a button may lead to: https, a host by its name, and no way to look like another one
    bool valid_url(const std::string &url, const std::vector<Parameter> &parameters)
    {
        constexpr std::string_view kStart = "https://";

        if (!url.starts_with(kStart) || url.size() > kMaxUrl)
        {
            return false;
        }

        std::size_t end = std::min(url.find_first_of("/?#", kStart.size()), url.size());
        std::string host = url.substr(kStart.size(), end - kStart.size());

        std::ranges::transform(host, host.begin(), [](char sign) { return sign >= 'A' && sign <= 'Z' ? static_cast<char>(sign + 32) : sign; });

        // The host is the one of the developer: no parameter can be a part of it, a brace is no sign of a host. Behind it only signs an address has
        bool signs = std::ranges::all_of(std::string_view(url).substr(end), [](char sign)
        {
            return (sign >= 'a' && sign <= 'z') || (sign >= 'A' && sign <= 'Z') || (sign >= '0' && sign <= '9') || std::string_view("/?#&=%-._~+,:;@!$*{}").contains(sign);
        });
        bool known = true;

        // And a parameter there is one that is made for it, a text of a player would lead wherever it likes
        each_piece(std::string_view(url).substr(end), parameters, [&known](std::string_view plain) { known = known && !plain.contains('{') && !plain.contains('}'); },
                   [&known](const Parameter &parameter) { known = known && parameter.kind == ParameterKind::Link; });

        return ansekai::game_mail::valid_host(host) && signs && known;
    }

    std::string percent(std::string_view text)
    {
        std::string out;

        for (unsigned char sign : text)
        {
            bool plain = (sign >= 'a' && sign <= 'z') || (sign >= 'A' && sign <= 'Z') || (sign >= '0' && sign <= '9') || sign == '-' || sign == '.' || sign == '_' || sign == '~';

            out += plain ? std::string(1, static_cast<char>(sign)) : std::format("%{:02X}", sign);
        }

        return out;
    }

    // A name like "kulup.com/gir" of a player would turn into a link in most mail apps, in the mail of a developer people trust
    std::string without_links(std::string_view text)
    {
        auto digit = [](char sign) { return sign >= '0' && sign <= '9'; };
        bool phone = std::ranges::count_if(text, digit) >= kPhoneDigits;
        std::string out;

        for (char sign : text)
        {
            out += sign;

            if (sign == '.' || sign == ':' || sign == '/' || sign == '@' || (phone && digit(sign)))
            {
                out += kBreak;
            }
        }

        return out;
    }

    // A text with the values in it
    std::string filled(std::string_view text, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values)
    {
        std::string out;

        each_piece(text, parameters, [&out](std::string_view plain) { out += plain; },
                   [&out, &values](const Parameter &parameter)
        {
            auto value = values.find(parameter.name);

            out += value == values.end() ? "" : parameter.kind == ParameterKind::Player ? without_links(value->second) : value->second;

            // The same name a thousand times in a text, with a long value: it stops here and not when it is written
            if (out.size() > kMaxFilled)
            {
                throw ansekai::game_mail::TooLarge("a mail with its values in it is too large");
            }
        });

        return out;
    }

    std::string filled_url(const std::string &url, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values)
    {
        std::string out;

        each_piece(url, parameters, [&out](std::string_view plain) { out += plain; },
                   [&out, &values](const Parameter &parameter)
        {
            auto value = values.find(parameter.name);

            out += value == values.end() ? "" : percent(value->second);

            if (out.size() > kMaxUrl * 8)
            {
                throw ansekai::game_mail::TooLarge("an address with its values in it is too large");
            }
        });

        return out;
    }

    // The letters that can be read better on a color, by the light it really gives. The worse of the two is hard to read on some, the better one on none
    std::string letters_on(const std::string &color)
    {
        auto light = [](const std::string &of)
        {
            auto part = [&of](std::size_t at)
            {
                double value = std::stoi(of.substr(at, 2), nullptr, 16) / 255.0;

                return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
            };

            return part(1) * 0.2126 + part(3) * 0.7152 + part(5) * 0.0722;
        };
        auto contrast = [](double one, double other) { return (std::max(one, other) + 0.05) / (std::min(one, other) + 0.05); };

        return contrast(light(color), light("#17151f")) >= contrast(light(color), light("#ffffff")) ? "#17151f" : "#ffffff";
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

    // Does a filled address have a step that leads out of its folder, a browser follows it to another page
    bool steps_out(std::string_view url)
    {
        url = url.substr(0, url.find_first_of("?#"));

        for (std::size_t at = url.find('/', 8); at != std::string_view::npos;)
        {
            std::size_t end = url.find('/', at + 1);
            std::string_view step = url.substr(at + 1, end == std::string_view::npos ? end : end - at - 1);

            if (step == "." || step == "..")
            {
                return true;
            }

            at = end;
        }

        return false;
    }

    constexpr std::string_view kFont = "font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Helvetica,Arial,sans-serif;";

    // The page around the parts, in the tables mail apps understand. Nothing in it is loaded from anywhere
    std::string frame(const std::string &background, const std::string &rows, const std::string &below = "")
    {
        return std::format("<!doctype html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><meta name=\"color-scheme\" content=\"light\"><meta name=\"format-detection\" "
                           "content=\"telephone=no,date=no,address=no,email=no,url=no\"></head>"
                           "<body style=\"margin:0;padding:0;background:{0}\"><table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"table-layout:fixed;background:{0}\"><tr>"
                           "<td align=\"center\" style=\"padding:32px 16px\"><table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" "
                           "style=\"table-layout:fixed;max-width:560px;background:#ffffff;border-radius:20px\"><tr><td style=\"padding:32px\"><table role=\"presentation\" width=\"100%\" cellpadding=\"0\" "
                           "cellspacing=\"0\" style=\"table-layout:fixed\">{1}</table></td></tr></table>{2}</td></tr></table></body></html>",
                           background, rows, below);
    }

    std::string row(std::string_view inside, std::string_view style)
    {
        return std::format("<tr><td style=\"overflow-wrap:anywhere;word-break:break-word;{}\">{}</td></tr>", style, inside); // One long word pushes nothing out of the picture
    }

    std::string code_row(std::string_view code)
    {
        return row(std::format("<div style=\"display:inline-block;padding:14px 22px;border-radius:14px;background:#f6f3ee;font-family:Menlo,Consolas,monospace;font-size:24px;"
                               "font-weight:600;letter-spacing:2px;color:#17151f\">{}</div>",
                               code),
                   "padding:8px 0 16px");
    }

    // The sum PNG has behind every chunk
    uint32_t sum_of(std::string_view data)
    {
        uint32_t sum = 0xffffffffu;

        for (char sign : data)
        {
            sum ^= static_cast<unsigned char>(sign);

            for (int bit = 0; bit < 8; bit++)
            {
                sum = (sum >> 1) ^ (0xedb88320u & (0u - (sum & 1)));
            }
        }

        return ~sum;
    }

    uint32_t number_at(std::string_view data, std::size_t at)
    {
        return static_cast<uint32_t>(static_cast<unsigned char>(data[at])) << 24 | static_cast<uint32_t>(static_cast<unsigned char>(data[at + 1])) << 16 |
               static_cast<uint32_t>(static_cast<unsigned char>(data[at + 2])) << 8 | static_cast<uint32_t>(static_cast<unsigned char>(data[at + 3]));
    }
} // namespace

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
 * Read a template
 */
std::optional<Template> ansekai::game_mail::read_template(const json &content, std::string &wrong)
{
    auto refuse = [&wrong](const char *word)
    {
        wrong = word;
        return std::nullopt;
    };

    if (!content.is_object() || !std::ranges::all_of(content.items(), [](const auto &field)
    {
        constexpr std::array<std::string_view, 6> kFields{"subject", "accent", "background", "language", "parameters", "parts"};
        return std::ranges::contains(kFields, std::string_view(field.key()));
    }))
    {
        return refuse("invalid_template");
    }

    Template read;
    auto subject = clean_line(text_of(content, "subject"), kMaxSubject);

    if (!subject || subject->find_first_not_of(' ') == std::string::npos)
    {
        return refuse("invalid_subject");
    }

    read.subject = *subject;
    read.accent = text_of(content, "accent");
    read.background = text_of(content, "background");

    if (!valid_color(read.accent) || !valid_color(read.background))
    {
        return refuse("invalid_color");
    }

    json language = content.contains("language") ? content["language"] : json("en");

    if (language != "en" && language != "tr")
    {
        return refuse("invalid_language");
    }

    read.tr = language == "tr";

    json parameters = content.contains("parameters") ? content["parameters"] : json::array();

    if (!parameters.is_array() || parameters.size() > kMaxParameters)
    {
        return refuse("too_many_parameters");
    }

    for (const json &one : parameters)
    {
        Parameter parameter;
        json texts = one.is_object() ? one : json(nullptr);
        json most = texts.is_object() && texts.contains("most") ? texts["most"] : json(100);

        if (texts.is_object())
        {
            texts.erase("most");
        }

        auto kind = only_texts(texts, {"name", "kind", "sample"}) ? std::ranges::find(kKinds, std::string_view(text_of(texts, "kind")), &std::pair<std::string_view, ParameterKind>::first) : kKinds.end();

        parameter.name = text_of(texts, "name");

        if (kind == kKinds.end() || !valid_name(parameter.name) || std::ranges::contains(read.parameters, parameter.name, &Parameter::name) || !most.is_number_integer() || most.get<int64_t>() < 1 ||
            most.get<int64_t>() > static_cast<int64_t>(kMaxValue))
        {
            return refuse("invalid_parameter");
        }

        parameter.kind = kind->second;
        parameter.most = most.get<std::size_t>();

        auto sample = clean_text(text_of(texts, "sample"), parameter.most);

        if (!sample)
        {
            return refuse("invalid_parameter");
        }

        parameter.sample = *sample;
        read.parameters.push_back(std::move(parameter));
    }

    json parts = content.contains("parts") ? content["parts"] : json::array();

    if (!parts.is_array() || parts.empty() || parts.size() > kMaxParts)
    {
        return refuse(parts.is_array() && parts.empty() ? "no_parts" : "too_many_parts");
    }

    for (const json &one : parts)
    {
        auto type = only_texts(one, {"type", "text", "url", "image"}) ? std::ranges::find(kTypes, std::string_view(text_of(one, "type")), &std::pair<std::string_view, Part::Type>::first) : kTypes.end();

        if (type == kTypes.end())
        {
            return refuse("invalid_part");
        }

        Part part{.type = type->second, .text = "", .url = "", .image = ""};
        std::size_t most = part.type == Part::Type::Heading  ? kMaxHeading
                           : part.type == Part::Type::Text   ? kMaxText
                           : part.type == Part::Type::Button ? kMaxLabel
                           : part.type == Part::Type::Code   ? kMaxCode
                                                             : kMaxAlt;
        auto text = part.type == Part::Type::Text ? clean_text(text_of(one, "text"), most) : clean_line(text_of(one, "text"), most);
        bool needs_text = part.type != Part::Type::Line && part.type != Part::Type::Space && part.type != Part::Type::Image;

        if (!text || (needs_text && text->find_first_not_of(" \n") == std::string::npos))
        {
            return refuse("invalid_text");
        }

        part.text = part.type == Part::Type::Line || part.type == Part::Type::Space ? "" : *text;

        if (part.type == Part::Type::Button)
        {
            part.url = text_of(one, "url");

            if (!valid_url(part.url, read.parameters))
            {
                return refuse("invalid_url");
            }
        }

        if (part.type == Part::Type::Image)
        {
            part.image = text_of(one, "image");

            if (!ansekai::core::is_uuid(part.image))
            {
                return refuse("invalid_image");
            }
        }

        read.parts.push_back(std::move(part));
    }

    std::size_t texts = read.subject.size();

    for (const Part &part : read.parts)
    {
        texts += part.text.size() + part.url.size();
    }

    if (texts > kMaxTexts)
    {
        return refuse("mail_too_large");
    }

    if (images_of(read).size() > kMaxImages)
    {
        return refuse("too_many_images");
    }

    return read;
}

/**
 * A template as it is saved
 */
json ansekai::game_mail::template_json(const Template &content)
{
    json parameters = json::array();
    json parts = json::array();

    for (const Parameter &parameter : content.parameters)
    {
        parameters.push_back({{"name", parameter.name}, {"kind", std::string(std::ranges::find(kKinds, parameter.kind, &std::pair<std::string_view, ParameterKind>::second)->first)},
                              {"sample", parameter.sample}, {"most", parameter.most}});
    }

    for (const Part &part : content.parts)
    {
        json one = {{"type", std::string(std::ranges::find(kTypes, part.type, &std::pair<std::string_view, Part::Type>::second)->first)}};

        for (const auto &[name, value] : {std::pair<const char *, const std::string &>{"text", part.text}, {"url", part.url}, {"image", part.image}})
        {
            if (!value.empty())
            {
                one[name] = value;
            }
        }

        parts.push_back(std::move(one));
    }

    return {{"subject", content.subject}, {"accent", content.accent}, {"background", content.background}, {"language", content.tr ? "tr" : "en"}, {"parameters", parameters}, {"parts", parts}};
}

/**
 * The pictures of a template
 */
std::vector<std::string> ansekai::game_mail::images_of(const Template &content)
{
    std::vector<std::string> images;

    for (const Part &part : content.parts)
    {
        if (!part.image.empty() && !std::ranges::contains(images, part.image))
        {
            images.push_back(part.image);
        }
    }

    return images;
}

/**
 * Read the values of the parameters
 */
std::optional<std::map<std::string, std::string>> ansekai::game_mail::read_values(const Template &content, const std::map<std::string, std::string> &given, std::string &wrong, std::string &name)
{
    std::map<std::string, std::string> values;
    std::size_t bytes = 0;

    for (const Parameter &parameter : content.parameters)
    {
        auto found = given.find(parameter.name);

        name = parameter.name;

        if (found == given.end())
        {
            wrong = "missing_param";
            return std::nullopt;
        }

        auto value = parameter.kind == ParameterKind::Text ? clean_text(found->second, parameter.most) : clean_line(found->second, parameter.most);

        bytes += value ? value->size() : 0;

        if (!value || bytes > kMaxValues)
        {
            wrong = "bad_param";
            return std::nullopt;
        }

        values.emplace(parameter.name, *value);
    }

    // The value of a link stays in its place of the address, ".." would lead to another page
    for (const Part &part : content.parts)
    {
        if (part.type == Part::Type::Button && steps_out(filled_url(part.url, content.parameters, values)))
        {
            wrong = "bad_param";
            name = std::ranges::find(content.parameters, ParameterKind::Link, &Parameter::kind) != content.parameters.end()
                       ? std::ranges::find(content.parameters, ParameterKind::Link, &Parameter::kind)->name
                       : "";

            return std::nullopt;
        }
    }

    name.clear();

    return values;
}

/**
 * The samples as values
 */
std::map<std::string, std::string> ansekai::game_mail::samples(const Template &content)
{
    std::map<std::string, std::string> values;

    for (const Parameter &parameter : content.parameters)
    {
        values.emplace(parameter.name, parameter.sample);
    }

    return values;
}

/**
 * Write a mail from a template
 */
Written ansekai::game_mail::write_template(const Template &content, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &pictures, const Footer &footer)
{
    Written mail;
    std::string rows;

    // A long name in it is cut and stops no mail
    mail.subject = first_letters(clean_line(filled(content.subject, content.parameters, values), 100000).value_or(""), kMaxSubjectLetters);

    std::ptrdiff_t lines = 0;

    for (const Part &part : content.parts)
    {
        if (rows.size() > kMaxMail || mail.text.size() > kMaxMail)
        {
            throw TooLarge("a mail with its values in it is too large");
        }

        std::string text = without_gaps(filled(part.text, content.parameters, values));

        lines += std::ranges::count(text, '\n');

        if (lines > kMaxLines)
        {
            throw TooLarge("a mail has too many lines");
        }

        switch (part.type)
        {
        case Part::Type::Heading:
            rows += row(html_text(text), std::string(kFont) + "padding:0 0 12px;font-size:26px;line-height:1.25;font-weight:700;color:#17151f");
            mail.text += text + "\n\n";
            break;
        case Part::Type::Text:
            rows += row(html_text(text), std::string(kFont) + "padding:0 0 16px;font-size:16px;line-height:1.55;color:#3d3a46");
            mail.text += text + "\n\n";
            break;
        case Part::Type::Button:
        {
            std::string url = filled_url(part.url, content.parameters, values);

            rows += row(std::format("<a href=\"{}\" style=\"{}display:inline-block;padding:13px 24px;border-radius:999px;background:{};color:{};font-size:16px;font-weight:600;text-decoration:none\">{}</a>",
                                    html_text(url), kFont, content.accent, letters_on(content.accent), html_text(text)),
                        "padding:8px 0 20px");
            mail.text += text + ": " + url + "\n\n";
            break;
        }
        case Part::Type::Code:
            rows += code_row(html_text(text));
            mail.text += text + "\n\n";
            break;
        case Part::Type::Image:
        {
            auto picture = pictures.find(part.image);

            if (picture != pictures.end())
            {
                rows += row(std::format("<img src=\"{}\" alt=\"{}\" width=\"496\" style=\"display:block;width:100%;max-width:496px;height:auto;border-radius:14px\">", html_text(picture->second), html_text(text)),
                            "padding:0 0 18px");
            }

            mail.text += text.empty() ? "" : "[" + text + "]\n\n";
            break;
        }
        case Part::Type::Line:
            rows += row("<div style=\"height:1px;background:#e4dfd6;font-size:0;line-height:0\">&nbsp;</div>", "padding:8px 0 22px");
            mail.text += "---\n\n";
            break;
        case Part::Type::Space:
            rows += row("&nbsp;", "height:24px;font-size:0;line-height:24px");
            break;
        }
    }

    // Always the last thing and in letters that can be read on the color a developer picked. The first link asks about the kind, the second about the address
    std::string game = clean_line(footer.game, 200).value_or("");
    std::string why = content.tr ? "Bu mail " + game + " oyununda hesabın olduğu için geldi." : "You get this mail because you have an account in " + game + ".";
    std::string kind = content.tr ? "Bu tipte mail istemiyorum" : "No more mails of this kind";
    std::string address = content.tr ? "Bu adresten mail istemiyorum" : "No more mails from this address";
    std::string color = letters_on(content.background);
    auto link = [&color](const std::string &to, const std::string &words)
    {
        return std::format("<a href=\"{}\" style=\"color:{};text-decoration:underline\">{}</a>", html_text(to), color, html_text(words));
    };

    mail.html = frame(content.background, rows,
                      std::format("<table role=\"presentation\" width=\"100%\" cellpadding=\"0\" cellspacing=\"0\" style=\"table-layout:fixed;max-width:560px\"><tr><td align=\"center\" "
                                  "style=\"overflow-wrap:anywhere;{}padding:20px 12px 0;font-size:13px;line-height:1.7;color:{}\">{}<br>{}<br>{} &nbsp; {}</td></tr></table>",
                                  kFont, color, html_text(why), html_text(footer.address), link(footer.link, kind), link(footer.link + "&c=address", address)));

    if (mail.html.size() > kMaxMail)
    {
        throw TooLarge("a mail is too large");
    }

    mail.text += "--\n" + why + "\n" + kind + ": " + footer.link + "\n" + address + ": " + footer.link + "&c=address\n";

    return mail;
}

/**
 * Write a mail with a code
 */
Written ansekai::game_mail::write_code(const std::string &subject, const std::string &what, const std::string &code, const std::vector<std::string> &notes, const std::string &game,
                                       const std::string &accent, const std::string &logo)
{
    Written mail{.subject = subject, .text = what + "\n\n" + code + "\n\n", .html = ""};
    std::string color = valid_color(accent) ? accent : "#5b4bff";
    std::string rows = logo.empty() ? "" : row(std::format("<img src=\"{}\" alt=\"{}\" height=\"56\" style=\"display:block;height:56px;width:auto\">", html_text(logo), html_text(game)), "padding:0 0 22px");

    rows += row(html_text(what), std::string(kFont) + "padding:0 0 10px;font-size:17px;line-height:1.5;color:#17151f");
    rows += row(std::format("<div style=\"display:inline-block;padding:16px 26px;border-radius:16px;background:{};color:{};font-family:Menlo,Consolas,monospace;font-size:28px;font-weight:700;"
                            "letter-spacing:3px\">{}</div>",
                            color, letters_on(color), html_text(code)),
                "padding:8px 0 20px");

    for (const std::string &note : notes)
    {
        rows += row(html_text(note), std::string(kFont) + "padding:0 0 8px;font-size:14px;line-height:1.5;color:#5d5966");
        mail.text += note + "\n\n";
    }

    rows += row(html_text(game), std::string(kFont) + "padding:14px 0 0;font-size:14px;font-weight:600;color:#17151f");
    mail.text += game + "\n";
    mail.html = frame("#f6f3ee", rows);

    return mail;
}

/**
 * Keep what a PNG needs
 */
std::optional<Picture> ansekai::game_mail::clean_png(std::string_view data)
{
    constexpr std::string_view kSignature("\x89PNG\r\n\x1a\n", 8);
    constexpr std::array<std::string_view, 5> kKept{"IHDR", "PLTE", "tRNS", "IDAT", "IEND"};

    if (!data.starts_with(kSignature))
    {
        return std::nullopt;
    }

    Picture picture{.data = std::string(kSignature), .width = 0, .height = 0};
    bool pixels = false;

    for (std::size_t at = kSignature.size(); data.size() - at >= 12;)
    {
        std::size_t size = number_at(data, at);

        if (size > data.size() - at - 12)
        {
            return std::nullopt;
        }

        std::string_view type = data.substr(at + 4, 4);
        std::string_view chunk = data.substr(at, size + 12);

        // The sum over the name and the bytes of a chunk, one that was changed on the way is no picture
        if (sum_of(chunk.substr(4, size + 4)) != number_at(chunk, size + 8))
        {
            return std::nullopt;
        }

        if ((at == kSignature.size()) != (type == "IHDR"))
        {
            return std::nullopt;
        }

        if (type == "IHDR")
        {
            uint32_t width = size == 13 ? number_at(chunk, 8) : 0;
            uint32_t height = size == 13 ? number_at(chunk, 12) : 0;

            // A few bytes can be a picture of a billion points, which every mail app would unpack
            if (width == 0 || height == 0 || width > static_cast<uint32_t>(kMaxPictureSide) || height > static_cast<uint32_t>(kMaxPictureSide))
            {
                return std::nullopt;
            }

            picture.width = static_cast<int>(width);
            picture.height = static_cast<int>(height);
        }

        pixels = pixels || type == "IDAT";
        picture.data += std::ranges::contains(kKept, type) ? chunk : std::string_view();
        at += size + 12;

        if (type == "IEND")
        {
            return pixels ? std::optional(std::move(picture)) : std::nullopt;
        }
    }

    return std::nullopt;
}
