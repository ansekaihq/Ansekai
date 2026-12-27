#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

// A mail made of parts. What a developer puts together is a list of known parts with plain texts, checked field by field. The HTML is written here and
// nowhere else, and every text goes into it through one function: nothing anybody typed is ever HTML, a style or an address of a picture
namespace ansekai::game_mail
{
    enum class ParameterKind
    {
        Text,   // The code of the game wrote it
        Player, // A player did, like a name: nothing in it becomes something to click
        Link    // The last part of an address, like the id of an invite
    };

    struct Parameter
    {
        std::string name;
        ParameterKind kind = ParameterKind::Text;
        std::string sample;        // Shown in the preview
        std::size_t most = 100;    // Letters
    };

    struct Part
    {
        enum class Type
        {
            Heading,
            Text,
            Button,
            Code,
            Image,
            Line,
            Space
        };

        Type type = Type::Text;
        std::string text;  // Of a button its label, of a picture what it shows
        std::string url;   // Of a button
        std::string image; // The id of a picture
    };

    struct Template
    {
        std::string subject;
        std::string accent;     // #5b4bff
        std::string background;
        bool tr = false; // The language of what this server writes below it
        std::vector<Parameter> parameters;
        std::vector<Part> parts;
    };

    // Read a template and check all of it, an error is the word for the first thing that is wrong
    std::optional<Template> read_template(const nlohmann::json &content, std::string &wrong);

    // The template as it is saved: only the fields that are known, in their clean form
    nlohmann::json template_json(const Template &content);

    // The ids of its pictures
    std::vector<std::string> images_of(const Template &content);

    // The values of its parameters, cleaned. An error is missing_param or bad_param with the name
    std::optional<std::map<std::string, std::string>> read_values(const Template &content, const std::map<std::string, std::string> &given, std::string &wrong, std::string &name);

    // The samples in place of the values
    std::map<std::string, std::string> samples(const Template &content);

    struct Written
    {
        std::string subject;
        std::string text; // The same without anything to look at, for whoever reads it so
        std::string html;
    };

    // What stands below every mail of a template, outside of its colors and its parts: why it came and the two ways to get no more
    struct Footer
    {
        std::string game;
        std::string address;
        std::string link; // The page of the choices
    };

    // A mail of many values can grow without an end, this one is thrown for it
    struct TooLarge : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // Write the mail. The addresses of the pictures come from the caller, inside of a mail or for the preview
    Written write_template(const Template &content, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &pictures, const Footer &footer);

    // A text inside of HTML, every text of anybody comes through here
    std::string html_text(std::string_view text);

    // A mail with a code in the look of a game: the words are given, they are of this server
    Written write_code(const std::string &subject, const std::string &what, const std::string &code, const std::vector<std::string> &notes, const std::string &game, const std::string &accent,
                       const std::string &logo);

    struct Picture
    {
        std::string data;
        int width = 0;
        int height = 0;
    };

    // Take a PNG apart and keep what is needed to see it: no texts, no profiles, nothing behind its end. Empty when it isn't whole or too big
    std::optional<Picture> clean_png(std::string_view data);
} // namespace ansekai::game_mail
