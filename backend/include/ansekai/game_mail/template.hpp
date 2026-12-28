#pragma once

#include <array>
#include <cstddef>
#include <functional>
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
        Link,   // The last part of an address, like the id of an invite
        Picture // The whole address of a picture. Only ones of the same host as its sample count, so nobody brings a picture from elsewhere
    };

    struct Parameter
    {
        std::string name;
        ParameterKind kind = ParameterKind::Text;
        std::string sample;        // Shown in the preview
        std::size_t most = 100;    // Letters
    };

    // One text in each language that has it, by the name of the language like tr or pt-BR
    using Texts = std::map<std::string, std::string>;

    struct Part
    {
        enum class Type
        {
            Heading,
            Text,
            Button,
            Code,
            Image,
            Qr,
            Line,
            Space
        };

        Type type = Type::Text;
        Texts text = {};        // Of a button its label, of a picture what it shows
        std::string url = {};   // Where a button leads, where a picture lies that doesn't travel in the mail, or what a QR code holds
        std::string image = {}; // The id of a picture, of a QR code the one in its middle
        std::string role = {};  // In a mail with a code: which of the words of this server stands here

        // How it looks. The numbers are points, only the ones its type has count
        std::string align = "left";
        std::string font = {}; // Empty is the one of the mail
        std::string ink = {};  // The color of its letters, or of the squares of a QR code
        std::string fill = {}; // Of a button, a code box, a line and behind a QR code
        std::string dots = {}; // The shapes of a QR code, its corners and their color
        std::string eyes = {};
        std::string accent = {};
        int size = 16;
        int corners = 14;
        int above = 0;
        int below = 0;
        int height = 0;   // Of a line and a space. Of a picture too, 0 is the one it has by itself
        int width = 100;  // Of a picture and a QR code, percent of its place
        bool wide = false; // A button or a code box over its whole place
    };

    struct Template
    {
        Texts subject;
        std::vector<std::string> languages; // At least one
        std::string language;               // The one a mail has when nobody asks for another
        bool stops = false;                 // A mail in a language that isn't there doesn't go out, else it goes out in the one above
        bool warns = true;                  // The logs of the game say so then
        std::string background;
        std::string card;      // The color behind the parts
        std::string font = {}; // One of fonts(), empty is the one of the phone or the computer
        std::vector<Parameter> parameters;
        std::vector<std::vector<Part>> rows; // Up to three parts beside each other
    };

    // Read a template and check all of it, an error is the word for the first thing that is wrong
    std::optional<Template> read_template(const nlohmann::json &content, std::string &wrong);

    // The template as it is saved: only the fields that are known, in their clean form
    nlohmann::json template_json(const Template &content);

    // What a small picture of it needs: the first rows in its own language
    nlohmann::json template_card(const Template &content);

    // The language a mail goes out in: the one that was asked for, else one that is close to it, pt-BR for pt and tr for tr-TR. Nothing when it has neither
    // and doesn't go out in another one
    std::optional<std::string> pick_language(const Template &content, std::string_view asked);

    // The ids of its pictures, also of the ones inside of a QR code
    std::vector<std::string> images_of(const Template &content);

    // The fonts by their names, with what a mail app gets to look for. Mail apps load none, so these are the ones phones and computers have
    const std::map<std::string, std::string, std::less<>> &fonts();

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

    // The words of it in every language that has its own, for the panel
    struct FootText
    {
        std::string why;
        std::string kind;
        std::string address;
    };

    std::map<std::string, FootText> foot_texts(const std::string &game);

    // A mail of many values can grow without an end, this one is thrown for it
    struct TooLarge : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // The pictures a mail carries, by the names they have in it: the ones of the template, cut when they have a height, and its QR codes. The bytes of its
    // pictures come by their ids. A preview is for a browser that cuts them itself, so it gets them whole
    std::map<std::string, std::string> drawn(const Template &content, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &images, bool whole = false);

    // Only their names, that takes no time
    std::vector<std::string> names_of_pictures(const Template &content, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &images);

    // Does it take time to make them: a QR code is drawn, and a picture with a height is cut
    bool needs_drawing(const Template &content);

    // The name of one of them. A place is the points a part has, the number of a QR code counts from the top
    std::string picture_name(const Part &part, int place, int number);

    // Write the mail in one of its languages, a text that has no words in it stands there in the first language of the template. The addresses of the pictures
    // come from the caller by their names, inside of a mail or for the preview
    Written write_template(const Template &content, const std::string &language, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &pictures,
                           const Footer &footer);

    // The mails with codes are templates too. Their words are of this server, a player has to be able to trust them: a developer picks where they stand and how
    // they look, with pictures, lines and spaces between them. No parameter gets in there, these mails go to addresses nobody proved
    inline constexpr std::array<std::string_view, 5> kCodeRoles{"what", "code", "life", "not_you", "game"};

    std::optional<Template> read_code_design(const nlohmann::json &content, std::string &wrong);

    // How they look before anybody changed it, with the color and the logo of a game. The width is the one of the logo in percent
    Template code_design(const std::string &accent = "#5b4bff", const std::string &logo = "", int width = 30);

    // Put the words into the design and write it
    Written write_code(const Template &design, const std::map<std::string, std::string> &words, const std::string &subject, const std::string &language,
                       const std::map<std::string, std::string> &pictures);

    // The points between the two sides of a mail, and between two parts beside each other. The panel draws with the same numbers
    inline constexpr int kInside = 496;
    inline constexpr int kBetween = 14;

    // How much of it a part has that stands beside others
    constexpr int place_of(std::size_t beside)
    {
        return (kInside - kBetween * (static_cast<int>(beside) - 1)) / static_cast<int>(beside);
    }

    // A text inside of HTML, every text of anybody comes through here
    std::string html_text(std::string_view text);

    struct Picture
    {
        std::string data;
        int width = 0;
        int height = 0;
    };

    // Take a PNG apart and keep what is needed to see it: no texts, no profiles, nothing behind its end. Empty when it isn't whole or too big
    std::optional<Picture> clean_png(std::string_view data);
} // namespace ansekai::game_mail
