#include "ansekai/game_mail/qr.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>

/**
 * Usings
 */
using ansekai::game_mail::Modules;

/**
 * Constants
 */
constexpr int kVersions = 20; // Up to 97 squares on a side

// By version, for a code that is read with 15% and with 30% of it lost: the bytes a block has to repair itself, and how many blocks there are
constexpr std::array<std::array<int, kVersions>, 2> kRepair = {{
    {10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26},
    {17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28},
}};
constexpr std::array<std::array<int, kVersions>, 2> kBlocks = {{
    {1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16},
    {1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25},
}};

namespace
{
    using Bytes = std::vector<uint8_t>;

    // The bytes a code of this version holds, with the ones for its repair
    int bytes_in(int version)
    {
        int squares = (16 * version + 128) * version + 64;

        if (version >= 2)
        {
            int marks = version / 7 + 2;

            squares -= (25 * marks - 10) * marks - 55 + (version >= 7 ? 36 : 0);
        }

        return squares / 8;
    }

    int room_in(int version, bool strong)
    {
        return bytes_in(version) - kRepair[strong][version - 1] * kBlocks[strong][version - 1];
    }

    uint8_t times(uint8_t one, uint8_t other)
    {
        int product = 0;

        for (int bit = 7; bit >= 0; bit--)
        {
            product = (product << 1) ^ ((product >> 7) * 0x11d);
            product ^= ((other >> bit) & 1) * one;
        }

        return static_cast<uint8_t>(product);
    }

    // The bytes that repair a block, by the way of Reed and Solomon
    Bytes repair_of(const Bytes &block, int count)
    {
        Bytes divisor(count);
        Bytes rest(count);
        uint8_t root = 1;

        divisor.back() = 1;

        for (int step = 0; step < count; step++)
        {
            for (int at = 0; at < count; at++)
            {
                divisor[at] = static_cast<uint8_t>(times(divisor[at], root) ^ (at + 1 < count ? divisor[at + 1] : 0));
            }

            root = times(root, 2);
        }

        for (uint8_t byte : block)
        {
            uint8_t factor = byte ^ rest.front();

            std::rotate(rest.begin(), rest.begin() + 1, rest.end());
            rest.back() = 0;

            for (int at = 0; at < count; at++)
            {
                rest[at] ^= times(divisor[at], factor);
            }
        }

        return rest;
    }

    // The text with its length and what fills the rest of the room
    Bytes held(std::string_view text, int version, bool strong)
    {
        std::vector<bool> bits;
        auto add = [&bits](uint32_t value, int count)
        {
            for (int bit = count - 1; bit >= 0; bit--)
            {
                bits.push_back((value >> bit & 1) != 0);
            }
        };

        add(4, 4); // Bytes, and not one of the ways to pack only digits
        add(static_cast<uint32_t>(text.size()), version < 10 ? 8 : 16);
        std::ranges::for_each(text, [&add](char sign) { add(static_cast<unsigned char>(sign), 8); });

        std::size_t room = static_cast<std::size_t>(room_in(version, strong)) * 8;

        bits.resize(std::min(bits.size() + 4, room));
        bits.resize((bits.size() + 7) / 8 * 8);

        for (uint32_t filler = 0xec; bits.size() < room; filler ^= 0xec ^ 0x11)
        {
            add(filler, 8);
        }

        Bytes data(bits.size() / 8);

        for (std::size_t bit = 0; bit < bits.size(); bit++)
        {
            data[bit / 8] |= static_cast<uint8_t>(bits[bit] << (7 - bit % 8));
        }

        return data;
    }

    // Cut into blocks, each with its repair, and dealt out like cards: a stain takes a little of every block and not all of one
    Bytes dealt(const Bytes &data, int version, bool strong)
    {
        int repair = kRepair[strong][version - 1];
        int count = kBlocks[strong][version - 1];
        int all = bytes_in(version);
        int shorter = count - all % count; // The first ones have a byte less
        std::vector<Bytes> blocks;
        std::vector<Bytes> repairs;
        Bytes out;

        for (int index = 0, at = 0; index < count; index++)
        {
            int size = all / count - repair + (index < shorter ? 0 : 1);

            blocks.emplace_back(data.begin() + at, data.begin() + at + size);
            repairs.push_back(repair_of(blocks.back(), repair));
            at += size;
        }

        for (std::size_t at = 0; at < blocks.back().size(); at++)
        {
            for (const Bytes &block : blocks)
            {
                if (at < block.size())
                {
                    out.push_back(block[at]);
                }
            }
        }

        for (int at = 0; at < repair; at++)
        {
            for (const Bytes &one : repairs)
            {
                out.push_back(one[at]);
            }
        }

        return out;
    }

    // The code while it is drawn: what a camera looks for stands fast, the text goes around it
    struct Sheet
    {
        Modules modules;
        std::vector<char> fast;

        explicit Sheet(int side) : modules{.side = side, .dark = std::vector<char>(static_cast<std::size_t>(side) * side)}, fast(static_cast<std::size_t>(side) * side) {}

        std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * modules.side + x; }

        void fix(int x, int y, bool dark)
        {
            if (x >= 0 && y >= 0 && x < modules.side && y < modules.side)
            {
                modules.dark[index(x, y)] = dark;
                fast[index(x, y)] = 1;
            }
        }
    };

    void draw_marks(Sheet &sheet, int version)
    {
        int side = sheet.modules.side;

        for (int at = 0; at < side; at++)
        {
            sheet.fix(6, at, at % 2 == 0);
            sheet.fix(at, 6, at % 2 == 0);
        }

        // The three corners with the light line around them
        for (auto [cx, cy] : {std::pair{3, 3}, std::pair{side - 4, 3}, std::pair{3, side - 4}})
        {
            for (int dy = -4; dy <= 4; dy++)
            {
                for (int dx = -4; dx <= 4; dx++)
                {
                    int ring = std::max(std::abs(dx), std::abs(dy));

                    sheet.fix(cx + dx, cy + dy, ring != 2 && ring != 4);
                }
            }
        }

        if (version >= 2)
        {
            int count = version / 7 + 2;
            int step = (version * 4 + count * 2 + 1) / (count * 2 - 2) * 2;
            std::vector<int> places{6};

            for (int index = count - 2; index >= 0; index--)
            {
                places.push_back(side - 7 - index * step);
            }

            for (int x : places)
            {
                for (int y : places)
                {
                    bool corner = (x == 6 && y == 6) || (x == 6 && y == places.back()) || (x == places.back() && y == 6);

                    for (int square = 0; square < 25 && !corner; square++)
                    {
                        int dx = square % 5 - 2;
                        int dy = square / 5 - 2;

                        sheet.fix(x + dx, y + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
                    }
                }
            }
        }

        if (version >= 7)
        {
            uint32_t rest = version;

            for (int step = 0; step < 12; step++)
            {
                rest = (rest << 1) ^ ((rest >> 11) * 0x1f25);
            }

            for (uint32_t bits = static_cast<uint32_t>(version) << 12 | rest, bit = 0; bit < 18; bit++)
            {
                int far = side - 11 + static_cast<int>(bit % 3);
                int near = static_cast<int>(bit / 3);

                sheet.fix(far, near, (bits >> bit & 1) != 0);
                sheet.fix(near, far, (bits >> bit & 1) != 0);
            }
        }
    }

    // How much repair the code has and which mask lies on it, twice
    void draw_format(Sheet &sheet, bool strong, int mask)
    {
        int side = sheet.modules.side;
        uint32_t data = (strong ? 2u : 0u) << 3 | static_cast<uint32_t>(mask);
        uint32_t rest = data;

        for (int step = 0; step < 10; step++)
        {
            rest = (rest << 1) ^ ((rest >> 9) * 0x537);
        }

        uint32_t bits = (data << 10 | rest) ^ 0x5412;

        for (int bit = 0; bit < 15; bit++)
        {
            bool dark = (bits >> bit & 1) != 0;

            sheet.fix(bit < 8 ? 8 : bit == 8 ? 7 : 14 - bit, bit < 6 ? bit : bit < 8 ? bit + 1 : 8, dark);
            sheet.fix(bit < 8 ? side - 1 - bit : 8, bit < 8 ? 8 : side - 15 + bit, dark);
        }

        sheet.fix(8, side - 8, true);
    }

    // The text runs up and down in pairs of columns, from the right to the left
    void draw_text(Sheet &sheet, const Bytes &bytes)
    {
        int side = sheet.modules.side;
        std::size_t bit = 0;

        for (int right = side - 1; right >= 1; right -= 2)
        {
            right = right == 6 ? 5 : right;

            for (int step = 0; step < side * 2; step++)
            {
                int x = right - step % 2;
                int y = ((right + 1) & 2) == 0 ? side - 1 - step / 2 : step / 2;

                if (!sheet.fast[sheet.index(x, y)] && bit < bytes.size() * 8)
                {
                    sheet.modules.dark[sheet.index(x, y)] = bytes[bit / 8] >> (7 - bit % 8) & 1;
                    bit++;
                }
            }
        }
    }

    bool turned(int mask, int x, int y)
    {
        switch (mask)
        {
        case 0:
            return (x + y) % 2 == 0;
        case 1:
            return y % 2 == 0;
        case 2:
            return x % 3 == 0;
        case 3:
            return (x + y) % 3 == 0;
        case 4:
            return (x / 3 + y / 2) % 2 == 0;
        case 5:
            return x * y % 2 + x * y % 3 == 0;
        case 6:
            return (x * y % 2 + x * y % 3) % 2 == 0;
        default:
            return ((x + y) % 2 + x * y % 3) % 2 == 0;
        }
    }

    // How hard a code is to read: long runs, blocks of one color, something that looks like a corner, and too much of one color
    int trouble(const Modules &modules)
    {
        int side = modules.side;
        int sum = 0;
        int dark = 0;

        for (bool down : {false, true})
        {
            for (int line = 0; line < side; line++)
            {
                int run = 0;
                uint32_t last = 0;
                bool before = false;

                for (int at = 0; at < side; at++)
                {
                    bool now = down ? modules.at(line, at) : modules.at(at, line);

                    run = at > 0 && now == before ? run + 1 : 1;
                    sum += run == 5 ? 3 : run > 5 ? 1 : 0;
                    before = now;
                    last = (last << 1 | (now ? 1u : 0u)) & 0x7ff;
                    sum += at >= 10 && (last == 0x5d0 || last == 0x05d) ? 40 : 0;
                }
            }
        }

        for (int y = 0; y < side; y++)
        {
            for (int x = 0; x < side; x++)
            {
                bool now = modules.at(x, y);

                dark += now;
                sum += x + 1 < side && y + 1 < side && now == modules.at(x + 1, y) && now == modules.at(x, y + 1) && now == modules.at(x + 1, y + 1) ? 3 : 0;
            }
        }

        int all = side * side;

        return sum + ((std::abs(dark * 20 - all * 10) + all - 1) / all - 1) * 10;
    }
} // namespace

/**
 * Write a text as a QR code
 */
std::optional<Modules> ansekai::game_mail::qr_modules(std::string_view text, bool strong)
{
    int version = 1;

    while (version <= kVersions && text.size() + (version < 10 ? 2 : 3) > static_cast<std::size_t>(room_in(version, strong)))
    {
        version++;
    }

    if (text.empty() || text.size() > kMaxQrText || version > kVersions)
    {
        return std::nullopt;
    }

    Sheet plain(version * 4 + 17);

    draw_marks(plain, version);
    draw_format(plain, strong, 0);
    draw_text(plain, dealt(held(text, version, strong), version, strong));

    Modules best;
    int least = INT_MAX;

    for (int mask = 0; mask < 8; mask++)
    {
        Sheet tried = plain;

        for (int y = 0; y < tried.modules.side; y++)
        {
            for (int x = 0; x < tried.modules.side; x++)
            {
                tried.modules.dark[tried.index(x, y)] ^= !tried.fast[tried.index(x, y)] && turned(mask, x, y);
            }
        }

        draw_format(tried, strong, mask);

        if (int now = trouble(tried.modules); now < least)
        {
            least = now;
            best = std::move(tried.modules);
        }
    }

    return best;
}
