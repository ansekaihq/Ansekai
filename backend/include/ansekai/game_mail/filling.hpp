#pragma once

#include "ansekai/game_mail/template.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Texts with parameters in them, and colors: what reading a template and writing a mail both need
namespace ansekai::game_mail
{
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

    // A text with the values in it. Throws TooLarge when they make it grow without an end
    std::string filled(std::string_view text, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values);

    // The same for the address of a button, a value is one piece of it and nothing else
    std::string filled_url(const std::string &url, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values);

    // What a QR code holds: an address like the one of a button, or a code of letters and digits like ABCD-1234. Nothing when it came out as anything else, the
    // camera of a phone opens whatever looks like an address
    std::optional<std::string> filled_qr(const std::string &holds, const std::vector<Parameter> &parameters, const std::map<std::string, std::string> &values);
    bool is_code(std::string_view text);

    // Does a filled address have a step that leads out of its folder, a browser follows it to another page
    bool steps_out(std::string_view url);

    // A color like #5b4bff, and nothing else that a style could take
    bool is_color(std::string_view color);

    // How well one color can be read on another, 1 is not at all and 21 is black on white
    double contrast(const std::string &one, const std::string &other);

    // The letters that can be read better on a color. The worse of the two is hard to read on some, the better one on none
    std::string letters_on(const std::string &color);
} // namespace ansekai::game_mail
