#include "ansekai/game_mail/template.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

/**
 * Usings
 */
using ansekai::game_mail::Picture;

/**
 * Constants
 */
constexpr int kMaxPictureSide = 1200;

namespace
{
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
