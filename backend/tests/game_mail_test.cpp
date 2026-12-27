#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/guard.hpp"
#include "ansekai/game_mail/letter.hpp"
#include "ansekai/game_mail/template.hpp"

#include <arpa/inet.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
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
    // One form for the sender and for everyone a mail goes to: nothing that ends a header, starts a second address or is another domain for curl
    void addresses_are_strict()
    {
        for (const char *good : {"no-reply@aaa.com", "Mia.K+game@mail.aaa.com.tr", "a@b.co", "o'neil@aaa.com", "x_1=2@xn--bcher-kva.example"})
        {
            ANSEKAI_CHECK(strict_address(good));
        }

        for (const char *bad : {"", "@", "a@", "@aaa.com", "a@b", "a@@aaa.com", "a@b@aaa.com", "a b@aaa.com", "a@aaa.com\r\nBcc: all@aaa.com", "a@aaa.com>,<b@bbb.com", "<a@aaa.com>",
                                "a,b@aaa.com", "\"a b\"@aaa.com", "a(note)@aaa.com", ".a@aaa.com", "a.@aaa.com", "a..b@aaa.com", "a@.aaa.com", "a@aaa.com.", "a@-aaa.com", "a@aaa-.com",
                                "a@127.0.0.1", "a@[127.0.0.1]", "a@aaa.1", "a%b@aaa.com", "a!b@aaa.com", "a|b@aaa.com", "a@\xef\xbd\x87mail.com", "\xc3\xb6@aaa.com", "a@aaa_b.com", "a\\@aaa.com",
                                "a@aaa.com;b", "a:b@aaa.com", "=?utf-8?q?a=40b.com?=@aaa.com", "a@aaa.com\n", "a\t@aaa.com", "a\x7f@aaa.com"})
        {
            ANSEKAI_CHECK(!strict_address(bad));
        }

        ANSEKAI_CHECK(!strict_address(std::string("a\0b@aaa.com", 11)));
        ANSEKAI_CHECK(strict_address(std::string(64, 'a') + "@aaa.com") && !strict_address(std::string(65, 'a') + "@aaa.com"));
        ANSEKAI_CHECK(!strict_address("a@" + std::string(64, 'a') + ".com") && !strict_address("a@" + std::string(250, 'a') + ".com"));
    }

    // A name only, in no way a number: the resolver reads 127.1, 0x7f000001 and 2130706433 as an address
    void hosts_are_names()
    {
        for (const char *good : {"smtp.gmail.com", "email-smtp.eu-central-1.amazonaws.com", "mail.test", "a1.b2.c3"})
        {
            ANSEKAI_CHECK(valid_host(good));
        }

        for (const char *bad : {"", ".", "localhost", "127.0.0.1", "127.1", "2130706433", "0x7f.1", "1.2.3.0x4", "[::1]", "::1", "smtp.gmail.com.", ".gmail.com", "smtp..com", "SMTP.gmail.com",
                                "smtp.gmail.com:25", "smtp.gmail.com/x", "smtp://gmail.com", "a@gmail.com", "gmail.com#x", "gmail.com?x", "gmail com", "gmail.com\r\n", "g\xc3\xb6gle.com", "a_b.com",
                                "gmail.com%00", "-a.com", "a-.com"})
        {
            ANSEKAI_CHECK(!valid_host(bad));
        }

        ANSEKAI_CHECK(!valid_host(std::string("mail.test\0.com", 14)));
    }

    void texts_are_clean()
    {
        ANSEKAI_CHECK(clean_line("Günaydın, 你好 👨‍👩‍👧", 100) == "Günaydın, 你好 👨‍👩‍👧");
        ANSEKAI_CHECK(clean_line("a\r\nBcc: b@c.com", 100) == "a Bcc: b@c.com");
        ANSEKAI_CHECK(clean_text("a\r\nb\n\nc\x01\x1b[31m\x7f", 100) == "a\nb\n\nc[31m");

        // The marks that turn a text around, the ones nobody sees, and the other ends of a line
        ANSEKAI_CHECK(clean_line("a\xe2\x80\xae" "b\xe2\x81\xa6" "c\xe2\x80\x8b" "d\xef\xbb\xbf" "e\xe2\x80\xa8" "f\xc2\x85" "g\xf3\xa0\x81\x81" "h", 100) == "abcdefgh");
        // The flag of England is made of such letters, with any other they stay out
        std::string england = "\xf0\x9f\x8f\xb4\xf3\xa0\x81\xa7\xf3\xa0\x81\xa2\xf3\xa0\x81\xa5\xf3\xa0\x81\xae\xf3\xa0\x81\xa7\xf3\xa0\x81\xbf";

        ANSEKAI_CHECK(clean_line("a" + england + "b", 100) == "a" + england + "b" && clean_line("a" + england.substr(4), 100) == "a");
        ANSEKAI_CHECK(clean_line(england.substr(0, 20), 100) == england.substr(0, 4) && clean_line("Pay\xc2\xad" "Pal", 100) == "PayPal");
        ANSEKAI_CHECK(!clean_line("a\xff", 100) && !clean_line("\xc0\x8a", 100) && !clean_line("\xed\xa0\x80", 100));

        // Letters count and not bytes
        ANSEKAI_CHECK(clean_line("ğğğğ", 4) && !clean_line("ğğğğğ", 4) && !clean_line(std::string(100000, 'a'), 10));
        ANSEKAI_CHECK(clean_line("", 4) == "" && clean_line(std::string("a\0b", 3), 4) == "ab");

        ANSEKAI_CHECK(clean_name("  Kedi Oyunları ", 60) == "Kedi Oyunları" && clean_name("   ", 60) == "");
        ANSEKAI_CHECK(clean_name("\xc2\xa0", 60) == "" && clean_name("\xe2\x80\x8d", 60) == "" && clean_name("\xe3\x85\xa4", 60) == "");

        for (const char *bad : {"support@bank.com", "Bank <a", "a>b", "a\"b", "a\\b", "a\xef\xbc\xa0" "b", "a\xef\xbc\x9c" "b", "a\xef\xb9\xab" "b"})
        {
            ANSEKAI_CHECK(!clean_name(bad, 60));
        }
    }

    // Whatever gets in, one header comes out: every line but the first starts with a space, and no word is longer than a reader takes
    void headers_stay_one()
    {
        ANSEKAI_CHECK(header_words("Your code") == "Your code");
        ANSEKAI_CHECK(header_words("Kod: ğ") == "=?UTF-8?B?S29kOiDEnw==?=");
        ANSEKAI_CHECK(header_words("a\r\nBcc: b@c.com").starts_with("=?UTF-8?B?") && header_words("=?UTF-8?B?QQ==?=").starts_with("=?UTF-8?B?PT9V"));

        std::string words = header_words([] { std::string text; for (int index = 0; index < 150; index++) text += "👾"; return text; }());

        for (std::size_t start = 0; start < words.size();)
        {
            std::size_t end = std::min(words.find("\r\n", start), words.size());

            ANSEKAI_CHECK(end - start <= 76 && (start == 0 || words[start] == ' '));
            start = end + 2;
        }
    }

    uint32_t ip(const char *text)
    {
        in_addr address{};

        ANSEKAI_CHECK(inet_pton(AF_INET, text, &address) == 1);

        return ntohl(address.s_addr);
    }

    // Both ends of every range that isn't of the public internet, and their neighbours
    void only_public_addresses()
    {
        struct Range
        {
            const char *first;
            const char *last;
        };

        for (const Range &range : {Range{"0.0.0.0", "0.255.255.255"}, {"10.0.0.0", "10.255.255.255"}, {"100.64.0.0", "100.127.255.255"}, {"127.0.0.0", "127.255.255.255"},
                                   {"168.63.129.16", "168.63.129.16"}, {"169.254.0.0", "169.254.255.255"}, {"172.16.0.0", "172.31.255.255"}, {"192.0.0.0", "192.0.0.255"},
                                   {"192.0.2.0", "192.0.2.255"}, {"192.31.196.0", "192.31.196.255"}, {"192.52.193.0", "192.52.193.255"}, {"192.88.99.0", "192.88.99.255"}, {"192.168.0.0", "192.168.255.255"},
                                   {"192.175.48.0", "192.175.48.255"}, {"198.18.0.0", "198.19.255.255"},
                                   {"198.51.100.0", "198.51.100.255"}, {"203.0.113.0", "203.0.113.255"}, {"224.0.0.0", "255.255.255.255"}})
        {
            ANSEKAI_CHECK(!public_address(ip(range.first)) && !public_address(ip(range.last)));
            ANSEKAI_CHECK(ip(range.first) == 0 || public_address(ip(range.first) - 1));
            ANSEKAI_CHECK(ip(range.last) == 0xffffffffu || public_address(ip(range.last) + 1));
        }

        ANSEKAI_CHECK(!public_address(ip("169.254.169.254")) && public_address(ip("8.8.8.8")) && public_address(ip("142.250.1.108")));
    }

    // The way of the tests leads to this machine under one name, and is no way for any other
    void the_test_server_is_one_name()
    {
        auto test = read_test_server("mail.test,127.0.0.1:4010,/tmp/ca.pem");
        auto to = [](const char *address, uint16_t port)
        {
            sockaddr_in socket{};

            socket.sin_family = AF_INET;
            socket.sin_port = htons(port);
            socket.sin_addr.s_addr = htonl(ip(address));

            return socket;
        };

        ANSEKAI_CHECK(!read_test_server("") && test && test->host == "mail.test" && test->address == "127.0.0.1" && test->port == 4010 && test->authority == "/tmp/ca.pem");
        ANSEKAI_CHECK(may_connect(to("127.0.0.1", 4010), "mail.test", test) && !may_connect(to("127.0.0.1", 4011), "mail.test", test));
        ANSEKAI_CHECK(!may_connect(to("127.0.0.2", 4010), "mail.test", test) && !may_connect(to("8.8.8.8", 4010), "mail.test", test));
        ANSEKAI_CHECK(!may_connect(to("127.0.0.1", 4010), "other.test", test) && !may_connect(to("127.0.0.1", 4010), "mail.test", std::nullopt));
        ANSEKAI_CHECK(may_connect(to("8.8.8.8", 587), "smtp.example.com", test) && may_connect(to("8.8.8.8", 587), "smtp.example.com", std::nullopt));

        sockaddr_in other = to("8.8.8.8", 587);

        other.sin_family = AF_INET6;
        ANSEKAI_CHECK(!may_connect(other, "smtp.example.com", std::nullopt));

        for (const char *bad : {"mail.test", "mail.test,127.0.0.1:4010", "mail.example.com,127.0.0.1:4010,/ca", "mail.test,10.0.0.1:4010,/ca", "mail.test,169.254.169.254:80,/ca", "mail.test,localhost:4010,/ca",
                                "mail.test,127.0.0.1:0,/ca", "mail.test,127.0.0.1:99999,/ca", "mail.test,127.0.0.1:40x,/ca", "mail.test,127.0.0.1:4010,", ",127.0.0.1:4010,/ca", "test,127.0.0.1:4010,/ca"})
        {
            bool thrown = false;

            try
            {
                read_test_server(bad);
            }
            catch (const std::runtime_error &)
            {
                thrown = true;
            }

            ANSEKAI_CHECK(thrown);
        }
    }
} // namespace

namespace
{
    using json = nlohmann::json;

    json gift()
    {
        return json::parse(R"({"subject":"A gift for {player}","accent":"#5b4bff","background":"#f6f3ee","language":"en",
            "parameters":[{"name":"player","kind":"player","sample":"Mia","most":40},{"name":"code","kind":"text","sample":"ABCD-1234","most":40},{"name":"id","kind":"link","sample":"42","most":40}],
            "parts":[{"type":"heading","text":"Hello {player}"},{"type":"text","text":"Here is {code} and {nobody}"},{"type":"button","text":"Open","url":"https://studio.example.com/gift/{id}?from=mail"},{"type":"code","text":"{code}"},{"type":"line"},{"type":"space"}]})");
    }

    std::string wrong_with(const json &content)
    {
        std::string wrong;

        return read_template(content, wrong) ? "" : wrong;
    }

    Written written(const std::map<std::string, std::string> &values)
    {
        std::string wrong;

        return write_template(*read_template(gift(), wrong), values, {}, {.game = "A <b> game", .address = "gifts@studio.example.com", .link = "https://ansekai.example.com/api/mail/choices?t=00"});
    }

    void templates_take_only_what_they_know()
    {
        ANSEKAI_CHECK(wrong_with(gift()).empty());

        std::string wrong;
        auto again = template_json(*read_template(gift(), wrong));

        ANSEKAI_CHECK(template_json(*read_template(again, wrong)) == again);

        for (const auto &[path, value, word] : std::vector<std::tuple<const char *, json, const char *>>{
                 {"/html", "<b>", "invalid_template"},           {"/subject", "", "invalid_subject"},          {"/subject", 5, "invalid_subject"},
                 {"/accent", "red", "invalid_color"},            {"/accent", "#fff;}", "invalid_color"},       {"/background", "url(x)", "invalid_color"},       {"/language", "de", "invalid_language"},
                 {"/language", nullptr, "invalid_language"},     {"/parts", json::array(), "no_parts"},        {"/parts", "x", "too_many_parts"},                {"/parts/0/style", "x", "invalid_part"},
                 {"/parts/0/type", "html", "invalid_part"},      {"/parts/0/text", 5, "invalid_part"},         {"/parts/0/text", " ", "invalid_text"},           {"/parts/2/url", "http://a.example.com", "invalid_url"},
                 {"/parameters/0/kind", "html", "invalid_parameter"}, {"/parameters/0/name", "Player", "invalid_parameter"}, {"/parameters/0/name", "code", "invalid_parameter"},
                 {"/parameters/0/most", 0, "invalid_parameter"}, {"/parameters/0/most", 1e9, "invalid_parameter"}, {"/parameters/0", "x", "invalid_parameter"}, {"/parameters", 5, "too_many_parameters"}})
        {
            json changed = gift();

            changed[json::json_pointer(path)] = value;

            if (wrong_with(changed) != word)
            {
                std::fprintf(stderr, "%s with %s gives %s\n", path, value.dump().c_str(), wrong_with(changed).c_str());
                std::abort();
            }
        }

        for (const json &content : {json(nullptr), json("x"), json::array(), json(5), json::object()})
        {
            ANSEKAI_CHECK(!wrong_with(content).empty());
        }
    }

    void nothing_typed_is_html()
    {
        json lines = gift();
        std::string wrong;

        lines["subject"] = "two\r\nBcc: all@example.com";
        ANSEKAI_CHECK(read_template(lines, wrong)->subject.find_first_of("\r\n") == std::string::npos);

        std::string evil = "<script>alert(1)</script>\"'&{code}";
        auto mail = written({{"player", evil}, {"code", evil}, {"id", evil}});

        ANSEKAI_CHECK(!mail.html.contains("<script") && !mail.html.contains("A <b> game") && mail.html.contains("A &lt;b&gt; game"));
        ANSEKAI_CHECK(mail.html.contains("{nobody}")); // A name that is none stays a text
        ANSEKAI_CHECK(!mail.html.contains("ABCD") && mail.html.contains("&amp;{code}")); // A value isn't read for names again
        ANSEKAI_CHECK(mail.html.contains("https://studio.example.com/gift/%3Cscript%3E"));

        // The two choices stand below, in both versions of the mail
        ANSEKAI_CHECK(mail.html.contains("No more mails of this kind") && mail.html.contains("choices?t=00&amp;c=address") && mail.text.contains("choices?t=00&c=address"));
    }

    void links_stay_with_the_developer()
    {
        // What a player calls itself is nothing to click
        auto mail = written({{"player", "win.example.com/now"}, {"code", "x"}, {"id", "../../evil?x=1&y=2#z"}});

        ANSEKAI_CHECK(!mail.html.contains("win.example.com") && !mail.text.contains("win.example.com"));

        // Also in the mail as it goes out, after everything is checked again. Each part of it is base64
        std::string whole = write_letter({.from = "a@studio.example.com", .sender_name = "", .to = "b@example.com", .subject = mail.subject, .text = mail.text, .html = mail.html, .pictures = {{"one", "PNG"}}, .token = "abc", .headers = {}});
        std::string text;

        for (std::size_t at = 0; (at = whole.find("base64\r\n", at)) != std::string::npos;)
        {
            at = whole.find("\r\n\r\n", at) + 4;

            std::string part = whole.substr(at, whole.find("\r\n--", at) - at);
            std::erase_if(part, [](char sign) { return sign == '\r' || sign == '\n'; });
            std::string opened(part.size(), '\0');

            ANSEKAI_CHECK(EVP_DecodeBlock(reinterpret_cast<unsigned char *>(opened.data()), reinterpret_cast<const unsigned char *>(part.data()), static_cast<int>(part.size())) > 0);
            text += opened;
        }

        ANSEKAI_CHECK(text.contains("win") && text.contains("gifts@studio.example.com") && !text.contains("win.example.com") && whole.contains("Content-ID: <one>"));
        ANSEKAI_CHECK(mail.text.contains("https://studio.example.com/gift/..%2F..%2Fevil%3Fx%3D1%26y%3D2%23z?from=mail"));

        // Nor is it a number to call, while a few digits stay as they are
        ANSEKAI_CHECK(!written({{"player", "Call +1 900 555 0199"}, {"code", "x"}, {"id", "1"}}).html.contains("555") && written({{"player", "Mia 2027"}, {"code", "x"}, {"id", "1"}}).html.contains("Mia 2027"));

        for (const char *url : {"http://studio.example.com", "https://", "https:///x", "https://{id}.example.com/", "https://{id}/", "https://studio.example.com@evil.example.com/", "https://127.0.0.1/", "https://studio.example.com:444/",
                                "javascript:alert(1)", "https://studio.example.com/{player}", "https://studio.example.com/{code}", "https://studio.example.com/{none}", "https://studio.example.com/a b", "https://studio.example.com/\"x",
                                "https://studio.example.com/<x>", "https://studio.example.com/\n", "//studio.example.com/", "https://studio.example.com\\@evil.example.com/", "HTTPS://studio.example.com/"})
        {
            json changed = gift();

            changed["parts"][2]["url"] = url;

            if (wrong_with(changed) != "invalid_url")
            {
                std::fprintf(stderr, "a button may lead to %s\n", url);
                std::abort();
            }
        }
    }

    void mails_have_an_end()
    {
        json content = gift();
        std::string text;

        for (int index = 0; index < 700; index++)
        {
            text += "{code} ";
        }

        content["parameters"][1]["most"] = 2000;
        content["parts"] = json::array();

        for (int index = 0; index < 30; index++)
        {
            content["parts"].push_back({{"type", "text"}, {"text", text}});
        }

        ANSEKAI_CHECK(wrong_with(content) == "mail_too_large");
        content["parts"].erase(content["parts"].begin() + 12, content["parts"].end());

        std::string wrong;
        auto read = read_template(content, wrong);
        bool thrown = false;

        ANSEKAI_CHECK(read);

        try
        {
            write_template(*read, {{"player", "a"}, {"code", std::string(2000, 'x')}, {"id", "1"}}, {}, {});
        }
        catch (const TooLarge &)
        {
            thrown = true;
        }

        ANSEKAI_CHECK(thrown);

        // Also the values can't push the choices out of a mail, neither with lines nor with one word
        content = gift();
        content["parameters"][1]["most"] = 2000;

        auto lines = write_template(*read_template(content, wrong), {{"player", "a"}, {"code", "a" + std::string(1999, '\n') + "b"}, {"id", "1"}}, {}, {});

        ANSEKAI_CHECK(!lines.html.contains("<br><br><br>") && lines.html.contains("overflow-wrap:anywhere") && lines.html.contains("table-layout:fixed"));

        // The values: all of them have to be there, in their length and without signs nobody sees. One that isn't known is left out
        std::string name;
        auto one = [&](const std::map<std::string, std::string> &given) { wrong.clear(); return read_values(*read_template(gift(), wrong), given, wrong, name); };

        ANSEKAI_CHECK(!one({{"player", "a"}, {"code", "b"}}) && wrong == "missing_param" && name == "id");
        ANSEKAI_CHECK(!one({{"player", std::string(41, 'a')}, {"code", "b"}, {"id", "1"}}) && wrong == "bad_param" && name == "player");
        ANSEKAI_CHECK(one({{"player", "a\r\nb"}, {"code", "b"}, {"id", "1"}})->at("player").find_first_of("\r\n") == std::string::npos); // A name is one line
        ANSEKAI_CHECK(one({{"player", "a"}, {"code", "b"}, {"id", "1"}, {"more", "x"}})->size() == 3);

        // A link stays where the developer put it
        for (const char *step : {".", ".."})
        {
            ANSEKAI_CHECK(!one({{"player", "a"}, {"code", "b"}, {"id", step}}) && wrong == "bad_param" && name == "id");
        }

        ANSEKAI_CHECK(one({{"player", "a"}, {"code", "b"}, {"id", "..."}}) && one({{"player", "a"}, {"code", "b"}, {"id", "../x"}}) && one({{"player", "a"}, {"code", "b"}, {"id", "v1.2"}}));
    }

    void pictures_are_only_pictures()
    {
        const std::string png("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\x01\0\0\0\x01\x08\x06\0\0\0\x1f\x15\xc4\x89\0\0\0\nIDATx\x9c\x63\0\x01\0\0\x05\0\x01\x0d\x0a\x2d\xb4\0\0\0\0IEND\xae\x42\x60\x82", 67);
        auto kept = clean_png(png);

        ANSEKAI_CHECK(kept && kept->data == png && kept->width == 1 && kept->height == 1);
        ANSEKAI_CHECK(clean_png(png + "<script>alert(1)</script>")->data == png); // Nothing behind its end stays

        for (std::size_t size = 0; size < png.size(); size++)
        {
            ANSEKAI_CHECK(!clean_png(png.substr(0, size)));
        }

        // Any changed byte is found: it is in the mark, a length, a name or under a sum
        for (std::size_t at = 0; at < png.size(); at++)
        {
            std::string changed = png;

            changed[at] = static_cast<char>(changed[at] ^ 1);
            ANSEKAI_CHECK(!clean_png(changed));
        }

        ANSEKAI_CHECK(!clean_png("GIF89a") && !clean_png("<svg xmlns=\"http://www.w3.org/2000/svg\"/>") && !clean_png(""));
    }
} // namespace

int main()
{
    addresses_are_strict();
    hosts_are_names();
    texts_are_clean();
    headers_stay_one();
    only_public_addresses();
    the_test_server_is_one_name();
    templates_take_only_what_they_know();
    nothing_typed_is_html();
    links_stay_with_the_developer();
    mails_have_an_end();
    pictures_are_only_pictures();

    std::puts("game mail tests passed");
}
