#include "ansekai/game_mail/filling.hpp"
#include "ansekai/game_mail/pixels.hpp"
#include "ansekai/game_mail/qr.hpp"
#include "ansekai/game_mail/template.hpp"

#include <nlohmann/json.hpp>
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using namespace ansekai::game_mail;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    using json = nlohmann::json;

    Pixels painted(int width, int height, bool clear, bool noisy)
    {
        Pixels pixels{.width = width, .height = height, .data = {}};
        uint32_t seed = 7;

        for (int point = 0; point < width * height; point++)
        {
            seed = seed * 1103515245 + 12345;

            uint32_t color = noisy ? seed >> 8 : static_cast<uint32_t>(point % width < width / 2 ? 0x5b4bff : 0x17151f);

            pixels.data.insert(pixels.data.end(), {static_cast<uint8_t>(color >> 16), static_cast<uint8_t>(color >> 8), static_cast<uint8_t>(color), static_cast<uint8_t>(clear ? point % 256 : 255)});
        }

        return pixels;
    }

    // What is written reads back the same, in each of the three ways it can be written
    void pictures_come_back()
    {
        for (bool clear : {false, true})
        {
            for (bool noisy : {false, true})
            {
                Pixels pixels = painted(97, 41, clear, noisy);
                std::string png = write_png(pixels);
                auto back = read_png(png);

                ANSEKAI_CHECK(back && back->width == 97 && back->height == 41 && clean_png(png)->data == png);

                for (std::size_t at = 0; at < pixels.data.size(); at++)
                {
                    ANSEKAI_CHECK(back->data[at] == pixels.data[at]);
                }
            }
        }
    }

    std::string with_sum(const std::string &name, const std::string &data)
    {
        auto number = [](std::size_t value) { return std::string{static_cast<char>(value >> 24), static_cast<char>(value >> 16), static_cast<char>(value >> 8), static_cast<char>(value)}; };
        std::string body = name + data;

        return number(data.size()) + body + number(crc32(0, reinterpret_cast<const Bytef *>(body.data()), static_cast<uInt>(body.size())));
    }

    std::string png_with(std::string head, const std::string &lines, const std::string &before = "")
    {
        uLongf size = compressBound(static_cast<uLong>(lines.size()));
        std::string packed(size, '\0');

        compress(reinterpret_cast<Bytef *>(packed.data()), &size, reinterpret_cast<const Bytef *>(lines.data()), static_cast<uLong>(lines.size()));
        packed.resize(size);

        return std::string("\x89PNG\r\n\x1a\n", 8) + with_sum("IHDR", head) + before + with_sum("IDAT", packed) + with_sum("IEND", "");
    }

    std::string head_of(int width, int height, int bits, int type, int steps = 0)
    {
        return {0, 0, static_cast<char>(width >> 8), static_cast<char>(width), 0, 0, static_cast<char>(height >> 8), static_cast<char>(height), static_cast<char>(bits), static_cast<char>(type), 0, 0, static_cast<char>(steps)};
    }

    // The sums are right in all of these, so it is the reader itself that has to say no: one that asks for more than it has, or for colors that aren't there
    void broken_pictures_are_none()
    {
        std::string line("\0abc", 4);

        ANSEKAI_CHECK(read_png(png_with(head_of(1, 1, 8, 2), line)));
        ANSEKAI_CHECK(!read_png(png_with(head_of(1200, 1200, 8, 6), line)) && !read_png(png_with(head_of(1, 1, 8, 2), line + "more")));
        ANSEKAI_CHECK(!read_png(png_with(head_of(0, 1, 8, 2), line)) && !read_png(png_with(head_of(1201, 1, 8, 2), line)) && !read_png(png_with(head_of(1, 1, 16, 2), line)));
        ANSEKAI_CHECK(!read_png(png_with(head_of(1, 1, 8, 2, 1), line)) && !read_png(png_with(head_of(1, 1, 8, 5), line)) && !read_png(png_with(head_of(1, 1, 8, 2), "\x05" "abc")));
        ANSEKAI_CHECK(!read_png(png_with(head_of(1, 1, 8, 3), std::string("\0\x01", 2), with_sum("PLTE", "abc"))) && !read_png(png_with(head_of(1, 1, 8, 3), std::string("\0\0", 2))));
        ANSEKAI_CHECK(read_png(png_with(head_of(1, 1, 8, 3), std::string("\0\0", 2), with_sum("PLTE", "abc")))->data == (std::vector<uint8_t>{'a', 'b', 'c', 255}));
        ANSEKAI_CHECK(!read_png("") && !read_png("GIF89a") && !read_png(png_with(head_of(1, 1, 8, 2), line).substr(0, 40)));

        std::string twice = png_with(head_of(1, 1, 8, 2), line, with_sum("IHDR", head_of(900, 900, 8, 6)));

        ANSEKAI_CHECK(!read_png(twice));
    }

    void pictures_get_a_shape()
    {
        Pixels wide = cut_to(painted(100, 50, false, false), 1);
        Pixels high = cut_to(painted(50, 100, false, true), 2);
        Pixels thin = cut_to(painted(1200, 1, false, false), 0.01);

        ANSEKAI_CHECK(wide.width == 50 && wide.height == 50 && wide.data.size() == 50 * 50 * 4 && wide.data[0] == 0x5b && wide.data[49 * 4] == 0x17);
        ANSEKAI_CHECK(high.width == 50 && high.height == 25 && high.data.size() == 50 * 25 * 4 && thin.width == 1 && thin.height == 1);

        // A wide one keeps its shape in a square, and nothing is above and below it
        Pixels small = fit_into(painted(200, 100, false, false), 20, 20);

        ANSEKAI_CHECK(small.data[3] == 0 && small.data[(10 * 20 + 2) * 4] == 0x5b && small.data[(10 * 20 + 2) * 4 + 3] == 255 && small.data[(10 * 20 + 17) * 4] == 0x17);
        ANSEKAI_CHECK(fit_into(painted(3, 2, true, true), 40, 40).data.size() == 40 * 40 * 4);
    }

    // The code another library makes of the same text, with the mask this one picks
    void codes_are_right()
    {
        const std::vector<std::string_view> right{"111111101000001111111", "100000101111101000001", "101110100110101011101", "101110101011001011101", "101110100011001011101", "100000100111101000001",
                                                  "111111101010101111111", "000000001111100000000", "101101110001101001011", "111001011101100010100", "011100110101010001111", "001010001011010001000",
                                                  "111101101010111100100", "000000001011011111001", "111111101011110011100", "100000101000000001110", "101110100010101001000", "101110101001001101010",
                                                  "101110101000101100100", "100000100100010101001", "111111101010010100100"};
        auto modules = qr_modules("ABCD-1234", false);

        ANSEKAI_CHECK(modules && modules->side == 21);

        for (int y = 0; y < 21; y++)
        {
            for (int x = 0; x < 21; x++)
            {
                ANSEKAI_CHECK(modules->at(x, y) == (right[y][x] == '1'));
            }
        }

        ANSEKAI_CHECK(!qr_modules("", false) && !qr_modules(std::string(kMaxQrText + 1, 'x'), false) && !modules->at(-1, 0) && !modules->at(0, 21));

        for (std::size_t size = 1; size <= kMaxQrText; size++)
        {
            ANSEKAI_CHECK(qr_modules(std::string(size, 'x'), true)->side >= qr_modules(std::string(size, 'x'), false)->side);
        }
    }

    // A camera looks into the middle of each square: there the picture says the same as the code, whatever its shapes are
    void codes_can_be_seen()
    {
        for (bool strong : {false, true})
        {
            auto modules = qr_modules("https://cube.example.com/join/8f3a1c", strong);
            Pixels logo = painted(40, 40, false, false);

            for (std::string_view dots : kQrDots)
            {
                for (std::string_view eyes : kQrEyes)
                {
                    int scale = qr_scale(*modules, 200);
                    Pixels fitted = fit_into(logo, qr_logo_side(*modules, scale), qr_logo_side(*modules, scale));
                    Pixels drawn = draw_qr(*modules, {.dots = std::string(dots), .eyes = std::string(eyes), .ink = "#17151f", .accent = "#5b4bff", .fill = "#ffffff"}, strong ? &fitted : nullptr, scale);
                    int differs = 0;
                    int cut = 0; // In the three corners

                    ANSEKAI_CHECK(drawn.width == (modules->side + 8) * scale && drawn.data[0] == 255);

                    for (int y = 0; y < modules->side; y++)
                    {
                        for (int x = 0; x < modules->side; x++)
                        {
                            std::size_t at = ((static_cast<std::size_t>(y + 4) * scale + scale / 2) * drawn.width + (x + 4) * scale + scale / 2) * 4;

                            bool eye = (x < 7 && y < 7) || (x >= modules->side - 7 && y < 7) || (x < 7 && y >= modules->side - 7);

                            (eye ? cut : differs) += (drawn.data[at] < 128) != modules->at(x, y);
                        }
                    }

                    // The logo hides some, a strong code is read without a third of it. A round ring has no corners, a camera finds it by the lines through its middle
                    ANSEKAI_CHECK(differs <= (strong ? modules->side * modules->side / 20 : 0) && cut <= (eyes == "square" ? 0 : 48));
                }
            }
        }
    }

    json card()
    {
        return json::parse(R"({"languages":["en"],"language":"en","font":"georgia","subject":{"en":"Come in"},
            "parameters":[{"name":"id","kind":"link","sample":"42","most":40},{"name":"code","kind":"text","sample":"ABCD-1234","most":300},{"name":"avatar","kind":"picture","sample":"https://cdn.example.com/mia.png","most":500}],
            "rows":[[{"type":"qr","url":"https://cube.example.com/join/{id}","image":"11111111-2222-3333-4444-555555555555","dots":"smooth","eyes":"drop","accent":"#5b4bff"},{"type":"qr","url":"{code}"}],
                    [{"type":"image","image":"11111111-2222-3333-4444-555555555555","height":124,"width":50}],[{"type":"image","url":"{avatar}","height":60}],[{"type":"image","image":"11111111-2222-3333-4444-555555555555"}]]})");
    }

    void mails_carry_them()
    {
        const std::string id = "11111111-2222-3333-4444-555555555555";
        std::string wrong;
        std::string name;
        auto content = read_template(card(), wrong);

        ANSEKAI_CHECK(content && template_json(*read_template(template_json(*content), wrong)) == template_json(*content));

        std::string png = write_png(painted(300, 300, false, true));
        auto values = read_values(*content, {{"id", "8f3a"}, {"code", "WXYZ 7"}, {"avatar", "https://CDN.example.com/leo.png?size=2"}}, wrong, name);
        auto pictures = drawn(*content, *values, {{id, png}});

        ANSEKAI_CHECK(pictures.size() == 4 && pictures.at(id) == png && pictures.contains("qr-0") && pictures.contains("qr-1"));

        auto cut = read_png(pictures.at(id + "-248x124"));

        ANSEKAI_CHECK(cut && cut->width == cut->height * 2 && clean_png(pictures.at("qr-0")) && clean_png(pictures.at("qr-1")));
        ANSEKAI_CHECK(drawn(*content, *values, {{id, png}}, true).at(id + "-248x124") == png); // A browser cuts it by itself
        ANSEKAI_CHECK(names_of_pictures(*content, *values, {{id, png}}).size() == 4 && pictures.contains(names_of_pictures(*content, *values, {{id, png}}).front()));
        ANSEKAI_CHECK(drawn(*content, *values, {}).size() == 2 && drawn(*content, *values, {}).at("qr-0") != pictures.at("qr-0")); // Without its logo it still is a code

        std::map<std::string, std::string> names;

        for (const auto &[one, data] : pictures)
        {
            names.emplace(one, "cid:" + one);
        }

        Written mail = write_template(*content, "en", *values, names, {});

        ANSEKAI_CHECK(mail.html.contains("src=\"cid:qr-0\" alt=\"https://cube.example.com/join/8f3a\"") && mail.html.contains("src=\"cid:qr-1\" alt=\"WXYZ 7\""));
        ANSEKAI_CHECK(mail.text.contains("https://cube.example.com/join/8f3a\n") && mail.text.contains("WXYZ 7\n") && mail.html.contains("src=\"cid:" + id + "-248x124\""));
        ANSEKAI_CHECK(mail.html.contains("src=\"https://CDN.example.com/leo.png?size=2\"") && mail.html.contains("height=\"60\"") && mail.html.contains("font-family:Georgia,"));

        // A value is a code or a piece of an address and nothing else, and a picture comes from where the sample is
        for (const auto &[parameter, value] : std::vector<std::pair<const char *, std::string>>{
                 {"code", "https://evil.example.org"}, {"code", "evil.example.org"}, {"code", ""}, {"code", "a\nb"}, {"code", std::string(201, 'a')}, {"id", ".."}, {"id", std::string(40, '/') + std::string(140, '/')},
                 {"avatar", "https://evil.example.org/mia.png"}, {"avatar", "https://cdn.example.com.evil.org/x"}, {"avatar", "http://cdn.example.com/x.png"}, {"avatar", "https://cdn.example.com@evil.org/x"},
                 {"avatar", "https://cdn.example.com/../x"}, {"avatar", "https://cdn.example.com/\" onload=\"x"}, {"avatar", "javascript:alert(1)"}, {"avatar", ""}, {"avatar", "//cdn.example.com/x"}})
        {
            std::map<std::string, std::string> given{{"id", "8f3a"}, {"code", "WXYZ"}, {"avatar", "https://cdn.example.com/leo.png"}};

            given[parameter] = value;

            if (read_values(*content, given, wrong, name) || wrong != "bad_param" || name != parameter)
            {
                std::fprintf(stderr, "%s as %s gives %s for %s\n", parameter, value.c_str(), wrong.c_str(), name.c_str());
                std::abort();
            }
        }
    }

    void only_what_a_camera_can_read()
    {
        std::string wrong;

        for (const auto &[path, value, word] : std::vector<std::tuple<const char *, json, const char *>>{
                 {"/rows/0/0/url", "", "invalid_qr"}, {"/rows/0/0/url", "http://cube.example.com", "invalid_qr"}, {"/rows/0/0/url", "javascript:alert(1)", "invalid_qr"}, {"/rows/0/0/url", "cube.example.com", "invalid_qr"},
                 {"/rows/0/0/url", "https://cube.example.com/{code}", "invalid_qr"}, {"/rows/0/0/url", "https://{id}.example.com/", "invalid_qr"}, {"/rows/0/0/url", "{nobody}", "invalid_qr"},
                 {"/rows/0/0/url", "{avatar}", "invalid_qr"}, {"/rows/0/0/url", "https://cube.example.com/" + std::string(200, 'x'), "invalid_qr"}, {"/parameters/1/kind", "player", "invalid_qr"},
                 {"/rows/0/0/dots", "star", "invalid_part"}, {"/rows/0/0/eyes", 5, "invalid_part"}, {"/rows/0/0/accent", "red", "invalid_color"}, {"/rows/0/0/accent", "#dddddd", "hard_to_scan"},
                 {"/rows/0/0/fill", "#000000", "hard_to_scan"}, {"/rows/0/0/text", {{"en", "x"}}, "invalid_part"}, {"/rows/0/0/width", 19, "invalid_part"}, {"/rows/0/0/image", "x", "invalid_image"},
                 {"/rows/0/0/font", "arial", "invalid_part"}, {"/font", "wingdings", "invalid_font"}, {"/font", "Arial;color:red", "invalid_font"}, {"/font", 5, "invalid_font"},
                 {"/rows/1/0/height", 601, "invalid_part"}, {"/rows/1/0/height", -1, "invalid_part"}, {"/rows/1/0/url", "https://cdn.example.com/a.png", "invalid_part"},
                 {"/rows/2/0/url", "http://cdn.example.com/a.png", "invalid_picture_url"}, {"/rows/2/0/url", "", "invalid_picture_url"}, {"/rows/2/0/url", "{code}", "invalid_picture_url"},
                 {"/rows/2/0/url", "https://cdn.example.com/{avatar}", "invalid_picture_url"}, {"/rows/2/0/url", "{avatar}{avatar}", "invalid_picture_url"}, {"/parameters/2/sample", "mia.png", "invalid_sample"},
                 {"/parameters/2/sample", "", "invalid_sample"}})
        {
            json changed = card();

            changed[json::json_pointer(path)] = value;
            wrong.clear();
            read_template(changed, wrong);

            if (wrong != word)
            {
                std::fprintf(stderr, "%s with %s gives %s\n", path, value.dump().c_str(), wrong.c_str());
                std::abort();
            }
        }

        json many = card();

        many["rows"].push_back(json::array({many["rows"][0][1], many["rows"][0][1]}));
        ANSEKAI_CHECK(!read_template(many, wrong) && wrong == "too_many_qrs");

        // Each shape of a picture is another file in the mail, however often one of them stands there
        many = card();

        for (int height : {70, 71, 71, 71})
        {
            many["rows"].push_back(json::array({json{{"type", "image"}, {"image", "11111111-2222-3333-4444-555555555555"}, {"height", height}}}));
        }

        ANSEKAI_CHECK(read_template(many, wrong) && needs_drawing(*read_template(many, wrong)));
        many["rows"].push_back(json::array({json{{"type", "image"}, {"image", "11111111-2222-3333-4444-555555555555"}, {"height", 72}}}));
        ANSEKAI_CHECK(!read_template(many, wrong) && wrong == "too_many_shapes");

        // Values that grow without an end are no code, and nothing is thrown for them
        many = card();
        many["rows"][0][0]["url"] = "https://cube.example.com/";

        for (int time = 0; time < 100; time++)
        {
            many["rows"][0][0]["url"] = many["rows"][0][0]["url"].get<std::string>() + "{id}";
        }

        many["parameters"][0]["sample"] = std::string(100, 'x');
        many["parameters"][0]["most"] = 100;
        ANSEKAI_CHECK(!read_template(many, wrong) && wrong == "invalid_qr");

        // Nobody sees what a code says or where a picture comes from, so neither stands among the words of this server
        for (const json &part : {json{{"type", "qr"}, {"url", "ABCD"}}, json{{"type", "image"}, {"url", "https://cdn.example.com/a.png"}}})
        {
            json design = template_json(code_design());

            design["rows"].push_back(json::array({part}));
            ANSEKAI_CHECK(!read_code_design(design, wrong) && wrong == "invalid_part");
        }

        json design = template_json(code_design());

        design["font"] = "verdana";
        design["rows"][0][0]["font"] = "impact";
        ANSEKAI_CHECK(read_code_design(design, wrong) && template_json(*read_code_design(design, wrong)) == design);

        // One that uses none of it is saved like before, a server of 1.22 can read it
        ANSEKAI_CHECK(!template_json(code_design()).contains("font"));
    }
} // namespace

int main()
{
    pictures_come_back();
    broken_pictures_are_none();
    pictures_get_a_shape();
    codes_are_right();
    codes_can_be_seen();
    mails_carry_them();
    only_what_a_camera_can_read();

    std::puts("mail pictures tests passed");
}
