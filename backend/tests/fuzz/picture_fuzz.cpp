#include "ansekai/game_mail/pixels.hpp"
#include "ansekai/game_mail/qr.hpp"
#include "ansekai/game_mail/template.hpp"

#include "check.hpp"

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The pictures of mails, which anyone with a free account can put up. The first byte of the input picks what the rest is: a whole file, the chunks of one
// that get their sums here, so the reader gets past its first checks, or the head and the lines of a small one. A picture it takes has exactly the points its
// sides say, reads back the same after it is written, and can be cut and drawn into a QR code
namespace
{
    std::string number(std::size_t value)
    {
        return {static_cast<char>(value >> 24), static_cast<char>(value >> 16), static_cast<char>(value >> 8), static_cast<char>(value)};
    }

    std::string chunk(const std::string &name, std::string_view data)
    {
        std::string body = name + std::string(data);

        return number(data.size()) + body + number(crc32(0, reinterpret_cast<const Bytef *>(body.data()), static_cast<uInt>(body.size())));
    }

    std::string packed(std::string_view lines)
    {
        uLongf size = compressBound(static_cast<uLong>(lines.size()));
        std::string out(size, '\0');

        compress(reinterpret_cast<Bytef *>(out.data()), &size, reinterpret_cast<const Bytef *>(lines.data()), static_cast<uLong>(lines.size()));
        out.resize(size);

        return out;
    }

    std::string file_of(std::string_view input)
    {
        const std::string mark("\x89PNG\r\n\x1a\n", 8);
        int way = input.empty() ? 0 : input[0] % 3;

        input.remove_prefix(input.empty() ? 0 : 1);

        if (way == 0 || input.size() < 8)
        {
            return std::string(input);
        }

        auto small = [&input](std::size_t at) { return static_cast<std::size_t>(static_cast<unsigned char>(input[at])); };
        std::string head = number(small(0) % 40 + 1) + number(small(1) % 40 + 1) + std::string{8, static_cast<char>(small(2) % 8), 0, 0, 0};
        std::size_t colors = small(3) % 64 * 3;
        std::string_view rest = input.substr(4);
        std::string palette(rest.substr(0, std::min(colors, rest.size())));

        rest.remove_prefix(std::min(colors, rest.size()));

        if (way == 1)
        {
            return mark + chunk("IHDR", input.substr(0, 13)) + chunk("PLTE", palette) + chunk("IDAT", rest) + chunk("IEND", "");
        }

        // As many bytes as this head asks for, the input again and again
        std::size_t each = head[9] == 2 ? 3 : head[9] == 4 ? 2 : head[9] == 6 ? 4 : 1;
        std::size_t line = (small(0) % 40 + 1) * each + 1;
        std::string lines;

        while (!rest.empty() && lines.size() < line * (small(1) % 40 + 1))
        {
            char sign = rest[lines.size() % rest.size()];

            lines += lines.size() % line == 0 ? static_cast<char>(sign & 7) : sign;
        }

        return mark + chunk("IHDR", head) + chunk("PLTE", palette) + chunk("tRNS", palette.substr(0, palette.size() / 4)) + chunk("IDAT", packed(lines)) + chunk("IEND", "");
    }
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, std::size_t size)
{
    using namespace ansekai::game_mail;

    std::string_view input(reinterpret_cast<const char *>(data), size);
    std::string file = file_of(input);
    auto kept = clean_png(file);
    auto pixels = read_png(file);

    FUZZ_CHECK(!kept || (kept->width <= 1200 && kept->height <= 1200));

    if (auto modules = qr_modules(input.substr(0, kMaxQrText), size % 2 == 0))
    {
        FUZZ_CHECK(modules->dark.size() == static_cast<std::size_t>(modules->side) * modules->side);

        if (pixels && size < 60)
        {
            int scale = qr_scale(*modules, 60);
            Pixels logo = fit_into(*pixels, qr_logo_side(*modules, scale), qr_logo_side(*modules, scale));
            Pixels drawn = draw_qr(*modules, {.dots = "smooth", .eyes = "drop", .ink = "#17151f", .accent = "#5b4bff", .fill = "#ffffff"}, &logo, scale);

            FUZZ_CHECK(read_png(write_png(drawn))->data == drawn.data);
        }
    }

    if (!pixels)
    {
        return 0;
    }

    FUZZ_CHECK(pixels->data.size() == static_cast<std::size_t>(pixels->width) * pixels->height * 4);

    auto back = read_png(write_png(*pixels));

    FUZZ_CHECK(back && back->width == pixels->width && back->height == pixels->height && back->data == pixels->data);

    Pixels cut = cut_to(*pixels, (static_cast<double>(size % 97) + 1) / 20);

    FUZZ_CHECK(cut.width >= 1 && cut.height >= 1 && cut.data.size() == static_cast<std::size_t>(cut.width) * cut.height * 4);

    return 0;
}
