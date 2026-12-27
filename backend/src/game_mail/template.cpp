#include "ansekai/game_mail/template.hpp"

#include "ansekai/content/content.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/game_mail/filling.hpp"
#include "ansekai/game_mail/forms.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <ranges>
#include <utility>

/**
 * Usings
 */
using ansekai::game_mail::Parameter;
using ansekai::game_mail::ParameterKind;
using ansekai::game_mail::Part;
using ansekai::game_mail::Template;
using ansekai::game_mail::Texts;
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
constexpr std::size_t kMaxBeside = 3; // Parts in one row
constexpr std::size_t kMaxLanguages = 20;
constexpr std::size_t kMaxParameters = 20;
constexpr std::size_t kMaxImages = 3;
constexpr std::ptrdiff_t kMaxPictures = 10; // The places they stand in, one may stand in many
constexpr std::size_t kMaxValue = 2000;
constexpr std::size_t kMaxValues = 16 * 1000;  // All of a mail together, in bytes: thousands of mails can wait
constexpr std::size_t kMaxTexts = 64 * 1000;   // All texts of a template in one language, in bytes
constexpr std::size_t kMaxAllTexts = 160 * 1000; // And in all of them
constexpr std::size_t kCardRows = 6;           // A small picture of a mail shows no more
constexpr double kReadable = 2.5;              // A word of this server is seen, whatever colors a developer picks

namespace
{
    constexpr std::array<std::pair<std::string_view, ParameterKind>, 3> kKinds = {{{"text", ParameterKind::Text}, {"player", ParameterKind::Player}, {"link", ParameterKind::Link}}};

    // A number of a part and the place it is kept in, with what it may be
    struct Number
    {
        std::string_view name;
        int Part::*place;
        int least;
        int most;
    };

    constexpr Number kAbove{"above", &Part::above, 0, 80};
    constexpr Number kBelow{"below", &Part::below, 0, 80};
    constexpr Number kSize{"size", &Part::size, 11, 44};
    constexpr Number kCorners{"corners", &Part::corners, 0, 40};
    constexpr Number kWidth{"width", &Part::width, 10, 100};

    // What each kind of part is made of. A field that isn't its own is refused and not left out: whoever sent it thinks that it does something
    struct Kind
    {
        std::string_view name;
        Part::Type type;
        std::size_t most;    // Letters of its text, 0 has none
        bool needs_text;
        bool has_ink;
        bool has_fill;
        bool has_wide;
        std::vector<Number> numbers;
        Part fresh;
    };

    const std::vector<Kind> &kinds()
    {
        static const std::vector<Kind> all = {
            {"heading", Part::Type::Heading, kMaxHeading, true, true, false, false, {kSize, kAbove, kBelow}, {.type = Part::Type::Heading, .ink = "#17151f", .size = 26, .below = 12}},
            {"text", Part::Type::Text, kMaxText, true, true, false, false, {kSize, kAbove, kBelow}, {.type = Part::Type::Text, .ink = "#3d3a46", .size = 16, .below = 16}},
            {"button", Part::Type::Button, kMaxLabel, true, true, true, true, {kSize, kCorners, kAbove, kBelow},
             {.type = Part::Type::Button, .ink = "#ffffff", .fill = "#5b4bff", .size = 16, .corners = 24, .above = 8, .below = 20}},
            {"code", Part::Type::Code, kMaxCode, true, true, true, true, {kSize, kCorners, kAbove, kBelow},
             {.type = Part::Type::Code, .ink = "#17151f", .fill = "#f6f3ee", .size = 24, .corners = 14, .above = 8, .below = 16}},
            {"image", Part::Type::Image, kMaxAlt, false, false, false, false, {kCorners, kWidth, kAbove, kBelow}, {.type = Part::Type::Image, .corners = 14, .below = 18}},
            {"line", Part::Type::Line, 0, false, false, true, false, {{"height", &Part::height, 1, 12}, kAbove, kBelow}, {.type = Part::Type::Line, .fill = "#e4dfd6", .above = 8, .below = 22, .height = 1}},
            {"space", Part::Type::Space, 0, false, false, false, false, {{"height", &Part::height, 4, 120}}, {.type = Part::Type::Space, .height = 24}},
        };

        return all;
    }

    const Kind &kind_of(Part::Type type)
    {
        return *std::ranges::find(kinds(), type, &Kind::type);
    }

    bool valid_name(std::string_view name)
    {
        return !name.empty() && name.size() <= 40 && ((name.front() >= 'a' && name.front() <= 'z')) &&
               std::ranges::all_of(name, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9') || sign == '_'; });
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

    // The first thing that is wrong, thrown out of the depths of a template
    struct Refused
    {
        const char *word;
    };

    bool blank(const std::string &text)
    {
        return text.find_first_not_of(" \n") == std::string::npos;
    }

    std::string color_of(const json &object, const char *name, const std::string &fresh)
    {
        std::string color = object.contains(name) ? text_of(object, name) : fresh;

        if (!ansekai::game_mail::is_color(color))
        {
            throw Refused{"invalid_color"};
        }

        return color;
    }

    // A text in its languages, only the ones the template has. What is empty isn't kept, the mail has the text of its first language there
    Texts texts_of(const json &given, const Template &content, std::size_t most, bool lines, const char *word)
    {
        Texts texts;

        if (!given.is_object())
        {
            throw Refused{word};
        }

        for (const auto &[language, value] : given.items())
        {
            auto text = !value.is_string() ? std::nullopt : lines ? ansekai::game_mail::clean_text(value.get<std::string>(), most) : ansekai::game_mail::clean_line(value.get<std::string>(), most);

            if (!std::ranges::contains(content.languages, language))
            {
                throw Refused{"invalid_language"};
            }

            if (!text)
            {
                throw Refused{word};
            }

            if (!blank(*text))
            {
                texts.emplace(language, std::move(*text));
            }
        }

        return texts;
    }

    // One part, with its words or in a mail with a code with the name of the ones it stands for
    Part part_of(const json &one, const Template &content, bool codes)
    {
        auto kind = one.is_object() ? std::ranges::find(kinds(), std::string_view(text_of(one, "type")), &Kind::name) : kinds().end();

        if (kind == kinds().end())
        {
            throw Refused{"invalid_part"};
        }

        Part part = kind->fresh;
        bool ours = codes && kind->needs_text;

        for (const auto &[name, value] : one.items())
        {
            auto number = std::ranges::find(kind->numbers, std::string_view(name), &Number::name);

            if (number != kind->numbers.end())
            {
                if (!value.is_number_integer() || value.get<int64_t>() < number->least || value.get<int64_t>() > number->most)
                {
                    throw Refused{"invalid_part"};
                }

                part.*number->place = value.get<int>();
                continue;
            }

            bool known = name == "type" || (name == "text" && kind->most > 0 && !codes) || (name == "role" && ours) || (name == "url" && part.type == Part::Type::Button) ||
                         (name == "image" && part.type == Part::Type::Image) || (name == "ink" && kind->has_ink) || (name == "fill" && kind->has_fill) || (name == "wide" && kind->has_wide) ||
                         (name == "align" && part.type != Part::Type::Line && part.type != Part::Type::Space);

            if (!known || (name == "wide" ? !value.is_boolean() : name != "text" && !value.is_string()))
            {
                throw Refused{"invalid_part"};
            }
        }

        part.ink = kind->has_ink ? color_of(one, "ink", part.ink) : "";
        part.fill = kind->has_fill ? color_of(one, "fill", part.fill) : "";
        part.wide = one.value("wide", false);
        part.align = one.contains("align") ? text_of(one, "align") : part.align;

        if (part.align != "left" && part.align != "center" && part.align != "right")
        {
            throw Refused{"invalid_part"};
        }

        if (ours)
        {
            part.role = text_of(one, "role");

            // The code stands in its box, the other words in texts
            if (!std::ranges::contains(ansekai::game_mail::kCodeRoles, part.role) || (part.type == Part::Type::Code) != (part.role == "code") ||
                (part.type != Part::Type::Code && part.type != Part::Type::Text && part.type != Part::Type::Heading))
            {
                throw Refused{"invalid_part"};
            }

            if (ansekai::game_mail::contrast(part.ink, part.fill.empty() ? content.card : part.fill) < kReadable)
            {
                throw Refused{"hard_to_read"};
            }

            return part;
        }

        if (kind->most > 0 && !codes)
        {
            part.text = texts_of(one.contains("text") ? one["text"] : json::object(), content, kind->most, part.type == Part::Type::Text, "invalid_text");

            if (kind->needs_text && !part.text.contains(content.language))
            {
                throw Refused{"invalid_text"};
            }
        }

        if (part.type == Part::Type::Button)
        {
            part.url = text_of(one, "url");

            if (!valid_url(part.url, content.parameters))
            {
                throw Refused{"invalid_url"};
            }
        }

        if (part.type == Part::Type::Image)
        {
            part.image = text_of(one, "image");

            if (!ansekai::core::is_uuid(part.image))
            {
                throw Refused{"invalid_image"};
            }
        }

        return part;
    }

    void read_rows(const json &content, Template &read, bool codes)
    {
        json rows = content.contains("rows") ? content["rows"] : json::array();
        std::size_t parts = 0;

        if (!rows.is_array())
        {
            throw Refused{"invalid_template"};
        }

        for (const json &row : rows)
        {
            if (!row.is_array() || row.empty() || row.size() > kMaxBeside)
            {
                throw Refused{"invalid_part"};
            }

            if ((parts += row.size()) > kMaxParts)
            {
                throw Refused{"too_many_parts"};
            }

            auto &beside = read.rows.emplace_back();

            for (const json &one : row)
            {
                beside.push_back(part_of(one, read, codes));
            }
        }

        if (parts == 0)
        {
            throw Refused{"no_parts"};
        }

        if (ansekai::game_mail::images_of(read).size() > kMaxImages || std::ranges::count(read.rows | std::views::join, Part::Type::Image, &Part::type) > kMaxPictures)
        {
            throw Refused{"too_many_images"};
        }
    }

    std::vector<Parameter> read_parameters(const json &content)
    {
        std::vector<Parameter> read;
        json parameters = content.contains("parameters") ? content["parameters"] : json::array();

        if (!parameters.is_array() || parameters.size() > kMaxParameters)
        {
            throw Refused{"too_many_parameters"};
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

            if (kind == kKinds.end() || !valid_name(parameter.name) || std::ranges::contains(read, parameter.name, &Parameter::name) || !most.is_number_integer() || most.get<int64_t>() < 1 ||
                most.get<int64_t>() > static_cast<int64_t>(kMaxValue))
            {
                throw Refused{"invalid_parameter"};
            }

            parameter.kind = kind->second;
            parameter.most = most.get<std::size_t>();

            auto sample = ansekai::game_mail::clean_text(text_of(texts, "sample"), parameter.most);

            if (!sample)
            {
                throw Refused{"invalid_parameter"};
            }

            parameter.sample = *sample;
            read.push_back(std::move(parameter));
        }

        return read;
    }

    // What 1.21.0 saved had one language, one color for its buttons and nothing beside each other. Its versions stay as they are, a mail may wait with one
    json from_first(const json &old)
    {
        std::string language = old.contains("language") ? text_of(old, "language") : "en";
        std::string accent = text_of(old, "accent");
        json content = {{"languages", {language}}, {"language", language}, {"subject", {{language, old.contains("subject") ? old["subject"] : json("")}}}, {"background", text_of(old, "background")},
                        {"rows", json::array()}};

        if (language != "en" && language != "tr")
        {
            throw Refused{"invalid_language"};
        }

        if (!ansekai::game_mail::is_color(accent))
        {
            throw Refused{"invalid_color"};
        }

        if (old.contains("parameters"))
        {
            content["parameters"] = old["parameters"];
        }

        if (!old["parts"].is_array())
        {
            throw Refused{"no_parts"};
        }

        for (const json &one : old["parts"])
        {
            if (!only_texts(one, {"type", "text", "url", "image"}))
            {
                throw Refused{"invalid_part"};
            }

            json part = one;
            std::string type = text_of(one, "type");

            if (type == "line" || type == "space")
            {
                part.erase("text");
            }
            else if (part.contains("text"))
            {
                part["text"] = {{language, part["text"]}};
            }

            if (type != "button")
            {
                part.erase("url");
            }
            else
            {
                part["fill"] = accent;
                part["ink"] = ansekai::game_mail::letters_on(accent);
            }

            if (type != "image")
            {
                part.erase("image");
            }

            // Said in full: with braces alone one compiler makes a list of it and the other one the part itself
            content["rows"].push_back(json::array({std::move(part)}));
        }

        return content;
    }

    bool has_only(const json &object, std::initializer_list<std::string_view> names)
    {
        return object.is_object() && std::ranges::all_of(object.items(), [&names](const auto &field) { return std::ranges::contains(names, std::string_view(field.key())); });
    }

    void read_content(const json &content, Template &read)
    {
        json languages = content.contains("languages") ? content["languages"] : json::array();

        for (const json &one : languages.is_array() ? languages : json::array())
        {
            std::string language = one.is_string() ? one.get<std::string>() : "";

            if (!ansekai::content::valid_language(language) || std::ranges::contains(read.languages, language) || read.languages.size() >= kMaxLanguages)
            {
                throw Refused{read.languages.size() >= kMaxLanguages ? "too_many_languages" : "invalid_language"};
            }

            read.languages.push_back(std::move(language));
        }

        read.language = text_of(content, "language");

        if (!std::ranges::contains(read.languages, read.language))
        {
            throw Refused{"invalid_language"};
        }

        std::string missing = content.contains("missing") ? text_of(content, "missing") : "default";

        if ((missing != "default" && missing != "stop") || (content.contains("warn") && !content["warn"].is_boolean()))
        {
            throw Refused{"invalid_template"};
        }

        read.stops = missing == "stop";
        read.warns = content.value("warn", true);
        read.subject = texts_of(content.contains("subject") ? content["subject"] : json(nullptr), read, kMaxSubject, false, "invalid_subject");

        if (!read.subject.contains(read.language))
        {
            throw Refused{"invalid_subject"};
        }

        read.background = color_of(content, "background", "#f6f3ee");
        read.card = color_of(content, "card", "#ffffff");
        read.parameters = read_parameters(content);
        read_rows(content, read, false);

        std::size_t all = 0;

        for (const std::string &language : read.languages)
        {
            auto size_in = [&language](const Texts &texts) { auto text = texts.find(language); return text == texts.end() ? 0 : text->second.size(); };
            std::size_t texts = size_in(read.subject);

            for (const Part &part : read.rows | std::views::join)
            {
                texts += size_in(part.text) + part.url.size();
            }

            if (texts > kMaxTexts || (all += texts) > kMaxAllTexts)
            {
                throw Refused{"mail_too_large"};
            }
        }
    }

    std::string lower(std::string_view text)
    {
        std::string out(text);

        std::ranges::transform(out, out.begin(), [](unsigned char letter) { return letter == '_' ? '-' : static_cast<char>(std::tolower(letter)); });

        return out;
    }
} // namespace

/**
 * Read a template
 */
std::optional<Template> ansekai::game_mail::read_template(const json &content, std::string &wrong)
{
    try
    {
        bool first = content.is_object() && !content.contains("rows") && !content.contains("languages");

        if (first ? !has_only(content, {"subject", "accent", "background", "language", "parameters", "parts"}) || !content.contains("parts")
                  : !has_only(content, {"subject", "background", "card", "languages", "language", "missing", "warn", "parameters", "rows"}))
        {
            throw Refused{first && has_only(content, {"subject", "accent", "background", "language", "parameters"}) ? "no_parts" : "invalid_template"};
        }

        Template read;
        read_content(first ? from_first(content) : content, read);

        return read;
    }
    catch (const Refused &refused)
    {
        wrong = refused.word;
        return std::nullopt;
    }
}

/**
 * Read how a mail with a code looks
 */
std::optional<Template> ansekai::game_mail::read_code_design(const json &content, std::string &wrong)
{
    try
    {
        if (!has_only(content, {"background", "card", "rows"}))
        {
            throw Refused{"invalid_template"};
        }

        Template read{.subject = {}, .languages = {"en"}, .language = "en", .background = color_of(content, "background", "#f6f3ee"), .card = color_of(content, "card", "#ffffff"), .parameters = {}, .rows = {}};

        read_rows(content, read, true);

        // All of the words and each of them once, a mail without its code or without the line for who never asked for it isn't one
        for (std::string_view role : kCodeRoles)
        {
            if (std::ranges::count(read.rows | std::views::join, role, &Part::role) != 1)
            {
                throw Refused{"words_missing"};
            }
        }

        return read;
    }
    catch (const Refused &refused)
    {
        wrong = refused.word;
        return std::nullopt;
    }
}

/**
 * How a mail with a code looks at first
 */
Template ansekai::game_mail::code_design(const std::string &accent, const std::string &logo, int width)
{
    std::string color = is_color(accent) ? accent : "#5b4bff";
    Template design{.subject = {}, .languages = {"en"}, .language = "en", .background = "#f6f3ee", .card = "#ffffff", .parameters = {}, .rows = {}};
    auto words = [&design](const char *role, int size, const char *ink, int above, int below)
    {
        Part part = kind_of(Part::Type::Text).fresh;

        part.role = role;
        part.size = size;
        part.ink = ink;
        part.above = above;
        part.below = below;
        design.rows.push_back({std::move(part)});
    };

    if (!logo.empty())
    {
        Part picture = kind_of(Part::Type::Image).fresh;

        picture.image = logo;
        picture.width = std::clamp(width, kWidth.least, kWidth.most);
        picture.corners = 0;
        picture.below = 22;
        design.rows.push_back({std::move(picture)});
    }

    words("what", 17, "#17151f", 0, 10);

    Part code = kind_of(Part::Type::Code).fresh;

    code.role = "code";
    code.fill = color;
    code.ink = letters_on(color);
    code.size = 28;
    code.corners = 16;
    code.below = 20;
    design.rows.push_back({std::move(code)});
    words("life", 14, "#5d5966", 0, 8);
    words("not_you", 14, "#5d5966", 0, 8);
    words("game", 14, "#17151f", 14, 0);

    return design;
}

/**
 * A template as it is saved
 */
json ansekai::game_mail::template_json(const Template &content)
{
    json rows = json::array();
    bool codes = std::ranges::any_of(content.rows | std::views::join, [](const Part &part) { return !part.role.empty(); });

    for (const auto &beside : content.rows)
    {
        json row = json::array();

        for (const Part &part : beside)
        {
            const Kind &kind = kind_of(part.type);
            json one = {{"type", std::string(kind.name)}};

            for (const auto &[name, value] : {std::pair<const char *, const std::string &>{"url", part.url}, {"image", part.image}, {"role", part.role}, {"ink", part.ink}, {"fill", part.fill}})
            {
                if (!value.empty())
                {
                    one[name] = value;
                }
            }

            if (kind.most > 0 && part.role.empty() && !codes)
            {
                one["text"] = part.text.empty() ? json::object() : json(part.text);
            }

            for (const Number &number : kind.numbers)
            {
                one[std::string(number.name)] = part.*number.place;
            }

            if (part.type != Part::Type::Line && part.type != Part::Type::Space)
            {
                one["align"] = part.align;
            }

            if (kind.has_wide)
            {
                one["wide"] = part.wide;
            }

            row.push_back(std::move(one));
        }

        rows.push_back(std::move(row));
    }

    json saved = {{"background", content.background}, {"card", content.card}, {"rows", rows}};

    // The words of a mail with a code are of this server, and so is everything that is about them
    if (codes)
    {
        return saved;
    }

    json parameters = json::array();

    for (const Parameter &parameter : content.parameters)
    {
        parameters.push_back({{"name", parameter.name}, {"kind", std::string(std::ranges::find(kKinds, parameter.kind, &std::pair<std::string_view, ParameterKind>::second)->first)},
                              {"sample", parameter.sample}, {"most", parameter.most}});
    }

    saved.update({{"subject", content.subject}, {"languages", content.languages}, {"language", content.language}, {"missing", content.stops ? "stop" : "default"}, {"warn", content.warns},
                  {"parameters", parameters}});

    return saved;
}

/**
 * What a small picture of a template needs
 */
json ansekai::game_mail::template_card(const Template &content)
{
    Template card = content;
    auto only = [&content](Texts &texts) { std::erase_if(texts, [&content](const auto &text) { return text.first != content.language; }); };

    card.rows.resize(std::min(card.rows.size(), kCardRows));
    card.languages = {content.language};
    only(card.subject);

    for (Part &part : card.rows | std::views::join)
    {
        only(part.text);
    }

    return template_json(card);
}

/**
 * The language of a mail
 */
std::optional<std::string> ansekai::game_mail::pick_language(const Template &content, std::string_view asked)
{
    if (asked.empty())
    {
        return content.language;
    }

    std::string wanted = lower(asked);
    std::string base = wanted.substr(0, wanted.find('-'));
    auto first = [&content](auto fits) { auto found = std::ranges::find_if(content.languages, fits); return found == content.languages.end() ? std::nullopt : std::optional(*found); };

    if (auto same = first([&](const std::string &one) { return lower(one) == wanted; }))
    {
        return same;
    }

    if (auto close = first([&](const std::string &one) { return lower(one) == base; }))
    {
        return close;
    }

    if (auto close = first([&](const std::string &one) { return lower(one).substr(0, one.find('-')) == base; }))
    {
        return close;
    }

    return content.stops ? std::nullopt : std::optional(content.language);
}

/**
 * The pictures of a template
 */
std::vector<std::string> ansekai::game_mail::images_of(const Template &content)
{
    std::vector<std::string> images;

    for (const Part &part : content.rows | std::views::join)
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

    // The value of a link stays in its place of the address, ".." would lead to another page and a very long one to none
    auto bad = [&](const Part &part)
    {
        try
        {
            return part.type == Part::Type::Button && steps_out(filled_url(part.url, content.parameters, values));
        }
        catch (const TooLarge &)
        {
            return true;
        }
    };

    if (std::ranges::any_of(content.rows | std::views::join, bad))
    {
        auto link = std::ranges::find(content.parameters, ParameterKind::Link, &Parameter::kind);

        wrong = "bad_param";
        name = link != content.parameters.end() ? link->name : "";

        return std::nullopt;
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
