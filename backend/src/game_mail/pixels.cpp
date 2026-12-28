#include "ansekai/game_mail/pixels.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <stdexcept>

/**
 * Usings
 */
using ansekai::game_mail::Pixels;

/**
 * Constants
 */
constexpr uint32_t kMaxSide = 1200; // The same clean_png takes
constexpr std::string_view kSignature("\x89PNG\r\n\x1a\n", 8);
constexpr std::size_t kPalette = 256;
constexpr int kLevel = 4; // Of zlib. Nearly as small as its best one in a third of the time, players wait for these pictures

namespace
{
    uint32_t number_at(std::string_view data, std::size_t at)
    {
        auto byte = [&](std::size_t index) { return static_cast<uint32_t>(static_cast<unsigned char>(data[at + index])); };

        return byte(0) << 24 | byte(1) << 16 | byte(2) << 8 | byte(3);
    }

    std::string number(uint32_t value)
    {
        return {static_cast<char>(value >> 24), static_cast<char>(value >> 16), static_cast<char>(value >> 8), static_cast<char>(value)};
    }

    // The byte of three neighbours that is nearest to what they say together
    uint8_t nearest(int left, int above, int corner)
    {
        int guess = left + above - corner;
        int from_left = std::abs(guess - left);
        int from_above = std::abs(guess - above);
        int from_corner = std::abs(guess - corner);

        return static_cast<uint8_t>(from_left <= from_above && from_left <= from_corner ? left : from_above <= from_corner ? above : corner);
    }

    // What a line keeps of a byte with one of the five filters, seen from the neighbours that are known already
    uint8_t foreseen(int filter, int left, int above, int corner)
    {
        switch (filter)
        {
        case 1:
            return static_cast<uint8_t>(left);
        case 2:
            return static_cast<uint8_t>(above);
        case 3:
            return static_cast<uint8_t>((left + above) / 2);
        case 4:
            return nearest(left, above, corner);
        default:
            return 0;
        }
    }

    std::string chunk(const std::string &name, const std::string &data)
    {
        std::string body = name + data;

        return number(static_cast<uint32_t>(data.size())) + body + number(static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef *>(body.data()), static_cast<uInt>(body.size()))));
    }

    std::string packed(const std::string &lines)
    {
        uLongf size = compressBound(static_cast<uLong>(lines.size()));
        std::string out(size, '\0');

        if (compress2(reinterpret_cast<Bytef *>(out.data()), &size, reinterpret_cast<const Bytef *>(lines.data()), static_cast<uLong>(lines.size()), kLevel) != Z_OK)
        {
            throw std::runtime_error("a picture didn't pack");
        }

        out.resize(size);

        return out;
    }

    std::string png_of(const Pixels &pixels, char type, const std::string &lines, const std::string &before)
    {
        std::string head = number(static_cast<uint32_t>(pixels.width)) + number(static_cast<uint32_t>(pixels.height)) + std::string{8, type, 0, 0, 0};

        return std::string(kSignature) + chunk("IHDR", head) + before + chunk("IDAT", packed(lines)) + chunk("IEND", "");
    }

    // A picture of a few colors, like a QR code: one byte for a point
    std::string with_palette(const Pixels &pixels, const std::map<uint32_t, uint8_t> &colors)
    {
        std::string palette(colors.size() * 3, '\0');
        std::string covers(colors.size(), '\0');
        std::string lines;

        for (const auto &[color, index] : colors)
        {
            palette[index * 3u] = static_cast<char>(color >> 24);
            palette[index * 3u + 1] = static_cast<char>(color >> 16);
            palette[index * 3u + 2] = static_cast<char>(color >> 8);
            covers[index] = static_cast<char>(color);
        }

        lines.reserve(static_cast<std::size_t>(pixels.width + 1) * pixels.height);

        for (std::size_t at = 0; at < pixels.data.size(); at += 4)
        {
            if (at % (static_cast<std::size_t>(pixels.width) * 4) == 0)
            {
                lines += '\0';
            }

            lines += static_cast<char>(colors.at(number_at({reinterpret_cast<const char *>(pixels.data.data()), pixels.data.size()}, at)));
        }

        return png_of(pixels, 3, lines, chunk("PLTE", palette) + chunk("tRNS", covers));
    }

    // Every other one, each line with the filter that leaves the smaller numbers: they pack best. The one from above is for drawings, the nearest one for photos
    std::string with_colors(const Pixels &pixels)
    {
        bool clear = false;

        for (std::size_t at = 3; at < pixels.data.size() && !clear; at += 4)
        {
            clear = pixels.data[at] != 255;
        }

        const int each = clear ? 4 : 3;
        const std::size_t length = static_cast<std::size_t>(pixels.width) * each;
        std::vector<uint8_t> before(length);
        std::vector<uint8_t> line(length);
        std::string lines;

        for (int y = 0; y < pixels.height; y++)
        {
            for (int x = 0; x < pixels.width; x++)
            {
                std::copy_n(pixels.data.begin() + (static_cast<std::ptrdiff_t>(y) * pixels.width + x) * 4, each, line.begin() + static_cast<std::ptrdiff_t>(x) * each);
            }

            std::string best;
            long least = -1;

            for (int filter : {2, 4})
            {
                std::string tried(1, static_cast<char>(filter));
                long sum = 0;

                for (std::size_t at = 0; at < length; at++)
                {
                    bool first = at < static_cast<std::size_t>(each);
                    auto left = static_cast<uint8_t>(line[at] - foreseen(filter, first ? 0 : line[at - each], before[at], first ? 0 : before[at - each]));

                    tried += static_cast<char>(left);
                    sum += left < 128 ? left : 256 - left;
                }

                if (least < 0 || sum < least)
                {
                    least = sum;
                    best = std::move(tried);
                }
            }

            lines += best;
            std::swap(before, line);
        }

        return png_of(pixels, clear ? 6 : 2, lines, "");
    }
} // namespace

/**
 * Unpack a PNG
 */
std::optional<Pixels> ansekai::game_mail::read_png(std::string_view png)
{
    std::string_view palette;
    std::string_view covers;
    std::string data;
    Pixels pixels;
    int type = -1;

    if (!png.starts_with(kSignature))
    {
        return std::nullopt;
    }

    for (std::size_t at = kSignature.size(); png.size() - at >= 12;)
    {
        std::size_t size = number_at(png, at);

        if (size > png.size() - at - 12)
        {
            return std::nullopt;
        }

        std::string_view name = png.substr(at + 4, 4);
        std::string_view body = png.substr(at + 8, size);

        if (name == "IHDR")
        {
            // Eight bits for a color and no steps. The sides decide how much memory it takes, so they come before everything
            if (type != -1 || size != 13 || number_at(body, 0) - 1 >= kMaxSide || number_at(body, 4) - 1 >= kMaxSide || body[8] != 8 || body.substr(10, 3) != std::string_view("\0\0\0", 3))
            {
                return std::nullopt;
            }

            pixels.width = static_cast<int>(number_at(body, 0));
            pixels.height = static_cast<int>(number_at(body, 4));
            type = body[9];
        }

        palette = name == "PLTE" ? body : palette;
        covers = name == "tRNS" ? body : covers;
        data += name == "IDAT" ? body : std::string_view();
        at += size + 12;

        if (name == "IEND")
        {
            break;
        }
    }

    const int each = type == 0 || type == 3 ? 1 : type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 0;

    if (each == 0 || palette.size() % 3 != 0)
    {
        return std::nullopt;
    }

    const std::size_t length = static_cast<std::size_t>(pixels.width) * each;
    const std::size_t whole = (length + 1) * static_cast<std::size_t>(pixels.height);
    std::vector<uint8_t> lines(whole);
    uLongf size = static_cast<uLongf>(whole);

    // It unpacks to exactly the bytes its sides ask for or it is none, so a small file can't take more than that
    if (uncompress(lines.data(), &size, reinterpret_cast<const Bytef *>(data.data()), static_cast<uLong>(data.size())) != Z_OK || size != whole)
    {
        return std::nullopt;
    }

    pixels.data.resize(static_cast<std::size_t>(pixels.width) * pixels.height * 4);

    std::vector<uint8_t> nothing(length);
    uint8_t *before = nothing.data();

    for (int y = 0; y < pixels.height; y++)
    {
        uint8_t *line = lines.data() + (length + 1) * y + 1;
        int filter = line[-1];

        if (filter > 4)
        {
            return std::nullopt;
        }

        for (std::size_t at = 0; at < length; at++)
        {
            bool first = at < static_cast<std::size_t>(each);

            line[at] = static_cast<uint8_t>(line[at] + foreseen(filter, first ? 0 : line[at - each], before[at], first ? 0 : before[at - each]));
        }

        for (int x = 0; x < pixels.width; x++)
        {
            const uint8_t *from = line + static_cast<std::size_t>(x) * each;
            uint8_t *to = pixels.data.data() + (static_cast<std::size_t>(y) * pixels.width + x) * 4;

            if (type == 3)
            {
                if (from[0] * 3u + 2 >= palette.size())
                {
                    return std::nullopt;
                }

                for (int color = 0; color < 3; color++)
                {
                    to[color] = static_cast<uint8_t>(palette[from[0] * 3u + color]);
                }

                to[3] = from[0] < covers.size() ? static_cast<uint8_t>(covers[from[0]]) : 255;
                continue;
            }

            bool gray = each < 3;

            to[0] = from[0];
            to[1] = from[gray ? 0 : 1];
            to[2] = from[gray ? 0 : 2];
            to[3] = each == 2 ? from[1] : each == 4 ? from[3] : 255;
        }

        before = line;
    }

    return pixels;
}

/**
 * Pack a PNG
 */
std::string ansekai::game_mail::write_png(const Pixels &pixels)
{
    std::map<uint32_t, uint8_t> colors;
    std::string_view data(reinterpret_cast<const char *>(pixels.data.data()), pixels.data.size());
    uint32_t last = 0;

    for (std::size_t at = 0; at < data.size(); at += 4)
    {
        uint32_t color = number_at(data, at);

        // Most points look like the one before
        if (at > 0 && color == last)
        {
            continue;
        }

        last = color;

        if (!colors.contains(color) && colors.size() == kPalette)
        {
            return with_colors(pixels);
        }

        colors.try_emplace(color, static_cast<uint8_t>(colors.size()));
    }

    return with_palette(pixels, colors);
}

/**
 * The middle of a picture
 */
Pixels ansekai::game_mail::cut_to(const Pixels &pixels, double ratio)
{
    Pixels cut;

    cut.width = std::clamp(static_cast<int>(std::lround(pixels.height * ratio)), 1, pixels.width);
    cut.height = std::clamp(static_cast<int>(std::lround(cut.width / ratio)), 1, pixels.height);
    cut.data.reserve(static_cast<std::size_t>(cut.width) * cut.height * 4);

    std::ptrdiff_t left = (pixels.width - cut.width) / 2;
    std::ptrdiff_t top = (pixels.height - cut.height) / 2;

    for (int y = 0; y < cut.height; y++)
    {
        auto from = pixels.data.begin() + ((top + y) * pixels.width + left) * 4;

        cut.data.insert(cut.data.end(), from, from + static_cast<std::ptrdiff_t>(cut.width) * 4);
    }

    return cut;
}

/**
 * A picture in a box
 */
Pixels ansekai::game_mail::fit_into(const Pixels &pixels, int width, int height)
{
    double scale = std::max(static_cast<double>(pixels.width) / width, static_cast<double>(pixels.height) / height);
    Pixels small{.width = width, .height = height, .data = std::vector<uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    double left = (width - pixels.width / scale) / 2;
    double top = (height - pixels.height / scale) / 2;

    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            // The part of the picture that lies below this point, each of its points for as much as it covers
            double x0 = std::max((x - left) * scale, 0.0);
            double x1 = std::min((x + 1 - left) * scale, static_cast<double>(pixels.width));
            double y0 = std::max((y - top) * scale, 0.0);
            double y1 = std::min((y + 1 - top) * scale, static_cast<double>(pixels.height));
            std::array<double, 3> color{};
            double cover = 0;

            for (int row = static_cast<int>(y0); row < y1; row++)
            {
                for (int column = static_cast<int>(x0); column < x1; column++)
                {
                    const uint8_t *from = pixels.data.data() + (static_cast<std::size_t>(row) * pixels.width + column) * 4;
                    double share = (std::min(row + 1.0, y1) - std::max<double>(row, y0)) * (std::min(column + 1.0, x1) - std::max<double>(column, x0)) * from[3];

                    cover += share;

                    for (std::size_t index = 0; index < 3; index++)
                    {
                        color[index] += share * from[index];
                    }
                }
            }

            uint8_t *to = small.data.data() + (static_cast<std::size_t>(y) * width + x) * 4;

            for (std::size_t index = 0; index < 3 && cover > 0; index++)
            {
                to[index] = static_cast<uint8_t>(std::lround(color[index] / cover));
            }

            to[3] = static_cast<uint8_t>(std::lround(std::min(cover / (scale * scale), 255.0)));
        }
    }

    return small;
}
