#include "ansekai/game_mail/forms.hpp"

#include "ansekai/wire/wire.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <cstdint>

/**
 * Constants
 */
constexpr std::size_t kMaxAddress = 254;
constexpr std::size_t kMaxLocal = 64;
constexpr std::size_t kMaxHost = 253;
constexpr std::size_t kMaxLabel = 63;
// The others an address may have are left out: old mail servers read ! % and | as a way to another host, and =? starts a word that a mail app decodes
constexpr std::string_view kLocalSigns = "._-+'=&~#$*/^{}";
constexpr std::size_t kWordBytes = 42;                       // Of UTF-8 in one word of a header, with its frame it stays below 75 letters

namespace
{
    bool letter(char sign)
    {
        return (sign >= 'a' && sign <= 'z') || (sign >= 'A' && sign <= 'Z');
    }

    bool digit(char sign)
    {
        return sign >= '0' && sign <= '9';
    }

    // Letters of a text and where the next one starts, the text is valid UTF-8
    uint32_t next_letter(std::string_view text, std::size_t &at)
    {
        auto first = static_cast<unsigned char>(text[at++]);
        int more = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : first >= 0xc0 ? 1 : 0;
        uint32_t value = more == 3 ? first & 0x07 : more == 2 ? first & 0x0f : more == 1 ? first & 0x1f : first;

        for (; more > 0; more--)
        {
            value = value << 6 | (static_cast<unsigned char>(text[at++]) & 0x3f);
        }

        return value;
    }

    // Nothing to see, but it changes what the letters around it look like or where a line ends
    bool hidden(uint32_t value)
    {
        return value < 0x20 || (value >= 0x7f && value <= 0x9f) || value == 0xad || value == 0x34f || value == 0x61c || value == 0x115f || value == 0x1160 || value == 0x17b4 ||
               value == 0x17b5 || value == 0x3164 || value == 0xffa0 || (value >= 0x1bca0 && value <= 0x1bca3) || (value >= 0x1d173 && value <= 0x1d17a) || (value >= 0x200b && value <= 0x200f) || (value >= 0x2028 && value <= 0x202e) ||
               (value >= 0x2060 && value <= 0x206f) || value == 0xfeff || (value >= 0xfff0 && value <= 0xfffb) || (value >= 0xe0000 && value <= 0xe0fff);
    }

    // The flags of England, Scotland and Wales are a black flag with a few of the letters nobody sees behind it. Where such a run ends, 0 when it is none
    std::size_t end_of_flag(std::string_view text, std::size_t at)
    {
        for (int letters = 0; letters <= 6 && at < text.size(); letters++)
        {
            uint32_t value = next_letter(text, at);

            if (value == 0xe007f)
            {
                return letters > 0 ? at : 0;
            }

            if (value < 0xe0030 || value > 0xe007a)
            {
                return 0;
            }
        }

        return 0;
    }

    std::optional<std::string> clean(std::string_view text, std::size_t most_letters, bool lines)
    {
        // Four bytes are the longest letter, a longer text isn't read at all
        if (text.size() > most_letters * 4 || !ansekai::wire::utf8(text))
        {
            return std::nullopt;
        }

        std::string kept;
        std::size_t letters = 0;

        for (std::size_t at = 0; at < text.size();)
        {
            std::size_t start = at;
            uint32_t value = next_letter(text, at);

            if (value == '\n' || value == '\t')
            {
                kept += value == '\n' && lines ? '\n' : ' ';
            }
            // The two joiners belong to writing: an emoji of a family falls apart into four people without them, and Persian words run together
            else if (!hidden(value) || value == 0x200c || value == 0x200d)
            {
                std::size_t flag = value == 0x1f3f4 ? end_of_flag(text, at) : 0;

                at = flag == 0 ? at : flag;
                kept += text.substr(start, at - start);
            }
            else
            {
                continue;
            }

            letters++;
        }

        return letters <= most_letters ? std::optional(kept) : std::nullopt;
    }

    std::string base64(std::string_view data)
    {
        std::string encoded(4 * ((data.size() + 2) / 3) + 1, '\0');
        int size = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(encoded.data()), reinterpret_cast<const unsigned char *>(data.data()), static_cast<int>(data.size()));

        encoded.resize(static_cast<std::size_t>(size));

        return encoded;
    }
} // namespace

/**
 * Is this a host by its name
 */
bool ansekai::game_mail::valid_host(std::string_view host)
{
    if (host.empty() || host.size() > kMaxHost)
    {
        return false;
    }

    std::size_t labels = 0;
    std::string_view last;

    for (std::size_t start = 0; start <= host.size(); labels++)
    {
        std::size_t end = std::min(host.find('.', start), host.size());
        last = host.substr(start, end - start);

        bool signs = std::ranges::all_of(last, [](char sign) { return (sign >= 'a' && sign <= 'z') || digit(sign) || sign == '-'; });

        if (last.empty() || last.size() > kMaxLabel || !signs || last.front() == '-' || last.back() == '-')
        {
            return false;
        }

        start = end + 1;
    }

    // 127.1, 0x7f.1 and 1.2.3.4 are ways to write an address, the last part of a name is never a number
    return labels >= 2 && letter(last.front());
}

/**
 * Is this an address a mail may have
 */
bool ansekai::game_mail::strict_address(std::string_view address)
{
    std::size_t at = address.find('@');

    if (address.size() > kMaxAddress || at == std::string_view::npos || at == 0 || at > kMaxLocal)
    {
        return false;
    }

    std::string_view local = address.substr(0, at);
    std::string host(address.substr(at + 1));

    std::ranges::transform(host, host.begin(), [](char sign) { return sign >= 'A' && sign <= 'Z' ? static_cast<char>(sign + 32) : sign; });

    return std::ranges::all_of(local, [](char sign) { return letter(sign) || digit(sign) || kLocalSigns.contains(sign); }) && local.front() != '.' && local.back() != '.' &&
           !local.contains("..") && valid_host(host);
}

/**
 * A text of one line
 */
std::optional<std::string> ansekai::game_mail::clean_line(std::string_view text, std::size_t most_letters)
{
    return clean(text, most_letters, false);
}

/**
 * A text with line breaks
 */
std::optional<std::string> ansekai::game_mail::clean_text(std::string_view text, std::size_t most_letters)
{
    return clean(text, most_letters, true);
}

/**
 * The name of a sender
 */
std::optional<std::string> ansekai::game_mail::clean_name(std::string_view text, std::size_t most_letters)
{
    // Also in the wide, small and other forms that look the same. The quotes of other languages stay, they border nothing
    constexpr std::array<uint32_t, 14> kBorders{'<', '>', '"', '@', '\\', 0xff1c, 0xff1e, 0xff02, 0xff20, 0xfe64, 0xfe65, 0xfe6b, 0x2039, 0x203a};
    auto name = clean(text, most_letters, false);

    if (!name)
    {
        return std::nullopt;
    }

    for (std::size_t at = 0; at < name->size();)
    {
        if (std::ranges::contains(kBorders, next_letter(*name, at)))
        {
            return std::nullopt;
        }
    }

    auto first = name->find_first_not_of(' ');
    bool seen = false;

    // A name of spaces and joiners alone is no name, a mail app would show nobody
    for (std::size_t at = 0; at < name->size();)
    {
        uint32_t value = next_letter(*name, at);

        seen = seen || (value != ' ' && value != 0xa0 && value != 0x200c && value != 0x200d && value != 0x202f && value != 0x205f && value != 0x2800 && value != 0x3000 &&
                        (value < 0x2000 || value > 0x200a) && (value < 0xfe00 || value > 0xfe0f));
    }

    return !seen ? std::string() : name->substr(first, name->find_last_not_of(' ') - first + 1);
}

/**
 * A line for a header
 */
std::string ansekai::game_mail::header_words(std::string_view line)
{
    // A line that ends inside of a header is the start of another one, so none gets in here whoever calls
    bool plain = std::ranges::all_of(line, [](char sign) { return sign >= 0x20 && sign < 0x7f; }) && !line.contains("=?") && line.size() <= 200;

    if (plain)
    {
        return std::string(line);
    }

    // Each word is whole letters, a reader may show them one by one
    std::string words;

    for (std::size_t start = 0; start < line.size();)
    {
        std::size_t end = std::min(line.size(), start + kWordBytes);

        while (end < line.size() && end > start + 1 && (static_cast<unsigned char>(line[end]) & 0xc0) == 0x80)
        {
            end--;
        }

        words += (words.empty() ? "=?UTF-8?B?" : "\r\n =?UTF-8?B?") + base64(line.substr(start, end - start)) + "?=";
        start = end;
    }

    return words;
}
