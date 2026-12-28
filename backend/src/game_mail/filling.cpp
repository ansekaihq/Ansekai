#include "ansekai/game_mail/filling.hpp"

#include "ansekai/game_mail/qr.hpp"

#include <algorithm>
#include <cmath>
#include <format>

/**
 * Usings
 */
using ansekai::game_mail::Parameter;
using ansekai::game_mail::ParameterKind;

/**
 * Constants
 */
constexpr std::size_t kMaxFilled = 60 * 1000; // One part with its values in it
constexpr std::size_t kMaxFilledUrl = 4000;
constexpr std::ptrdiff_t kPhoneDigits = 6;          // From here on a mail app may take digits for a number to call
constexpr std::string_view kBreak = "\xe2\x80\x8b"; // Nobody sees it, and a mail app that looks for addresses in a text stops there

namespace
{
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

    // The light a color really gives
    double light_of(const std::string &color)
    {
        auto part = [&color](std::size_t at)
        {
            double value = std::stoi(color.substr(at, 2), nullptr, 16) / 255.0;

            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };

        return part(1) * 0.2126 + part(3) * 0.7152 + part(5) * 0.0722;
    }
} // namespace

/**
 * A text with its values
 */
std::string ansekai::game_mail::filled(std::string_view text, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values)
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

/**
 * An address with its values
 */
std::string ansekai::game_mail::filled_url(const std::string &url, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values)
{
    std::string out;

    each_piece(url, parameters, [&out](std::string_view plain) { out += plain; },
               [&out, &values](const Parameter &parameter)
    {
        auto value = values.find(parameter.name);

        // The one kind that is an address and not a piece of one, it was looked at when it came
        out += value == values.end() ? "" : parameter.kind == ParameterKind::Picture ? value->second : percent(value->second);

        if (out.size() > kMaxFilledUrl)
        {
            throw ansekai::game_mail::TooLarge("an address with its values in it is too large");
        }
    });

    return out;
}

/**
 * Is a text a code and never an address
 */
bool ansekai::game_mail::is_code(std::string_view text)
{
    return std::ranges::all_of(text, [](char sign)
    {
        return (sign >= 'a' && sign <= 'z') || (sign >= 'A' && sign <= 'Z') || (sign >= '0' && sign <= '9') || sign == ' ' || sign == '-' || sign == '_';
    });
}

/**
 * What a QR code holds
 */
std::optional<std::string> ansekai::game_mail::filled_qr(const std::string &holds, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values)
{
    bool address = holds.starts_with("https://");
    std::string text = address ? filled_url(holds, parameters, values) : filled(holds, parameters, values);

    return !text.empty() && text.size() <= kMaxQrText && (address ? !steps_out(text) : is_code(text)) ? std::optional(std::move(text)) : std::nullopt;
}

/**
 * Does an address leave its folder
 */
bool ansekai::game_mail::steps_out(std::string_view url)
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

/**
 * Is a text a color
 */
bool ansekai::game_mail::is_color(std::string_view color)
{
    return color.size() == 7 && color[0] == '#' && std::ranges::all_of(color.substr(1), [](char sign) { return (sign >= '0' && sign <= '9') || (sign >= 'a' && sign <= 'f'); });
}

/**
 * How well a color can be read on another
 */
double ansekai::game_mail::contrast(const std::string &one, const std::string &other)
{
    double a = light_of(one);
    double b = light_of(other);

    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

/**
 * The letters for a color
 */
std::string ansekai::game_mail::letters_on(const std::string &color)
{
    return contrast(color, "#17151f") >= contrast(color, "#ffffff") ? "#17151f" : "#ffffff";
}
