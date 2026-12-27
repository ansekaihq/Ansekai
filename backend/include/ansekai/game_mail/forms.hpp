#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// What a customer or a player typed and what goes into a mail, each in one strict form. Everything passes here when it is saved and again when a mail is
// built, so no row of the database and no older version of the server can put anything else into a mail
namespace ansekai::game_mail
{
    // An address a mail may come from or go to: ASCII, one @, a host with a dot. No sign that a header or an SMTP command gives a meaning to
    bool strict_address(std::string_view address);

    // The name of a mail server or the host of an address in small letters, never a number of an address
    bool valid_host(std::string_view host);

    // A text of one line without control characters and without the marks that turn the direction of a text, empty when it isn't UTF-8 or has too many letters
    std::optional<std::string> clean_line(std::string_view text, std::size_t most_letters);

    // The same with line breaks
    std::optional<std::string> clean_text(std::string_view text, std::size_t most_letters);

    // The name a mail shows for its sender. One that has an address in it, or signs that look like the borders of one, is no name
    std::optional<std::string> clean_name(std::string_view text, std::size_t most_letters);

    // A clean line for a header, letters outside of ASCII go in words of base64
    std::string header_words(std::string_view line);
} // namespace ansekai::game_mail
