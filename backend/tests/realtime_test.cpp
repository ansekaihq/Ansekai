#include "anteiku/http/websocket.hpp"
#include "anteiku/realtime/hub.hpp"
#include "anteiku/realtime/realtime.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using anteiku::http::Frame;
using anteiku::http::FrameStatus;
using anteiku::http::make_frame;
using anteiku::http::Opcode;
using anteiku::http::read_frame;
using anteiku::http::socket_accept_key;
using anteiku::realtime::Access;
using anteiku::realtime::Hub;
using anteiku::realtime::parse_rules;
using anteiku::realtime::Reader;
using anteiku::realtime::valid_path;

// Stop the test if the condition is false, it also works in release builds
#define ANTEIKU_CHECK(condition)                                                                \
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
    std::string masked(uint8_t first, const std::string &payload)
    {
        const std::string mask = "\x01\x02\x03\x04";
        std::string frame(1, static_cast<char>(first));

        if (payload.size() < 126)
        {
            frame.push_back(static_cast<char>(0x80 | payload.size()));
        }
        else
        {
            frame.push_back(static_cast<char>(0x80 | 126));
            frame.push_back(static_cast<char>(payload.size() >> 8));
            frame.push_back(static_cast<char>(payload.size() & 0xff));
        }

        frame += mask;

        for (std::size_t index = 0; index < payload.size(); index++)
        {
            frame.push_back(static_cast<char>(payload[index] ^ mask[index % 4]));
        }

        return frame;
    }

    void test_paths()
    {
        ANTEIKU_CHECK(valid_path("config/version"));
        ANTEIKU_CHECK(valid_path("a.b:c-d_e/1"));
        ANTEIKU_CHECK(!valid_path(""));
        ANTEIKU_CHECK(!valid_path("/a"));
        ANTEIKU_CHECK(!valid_path("a/"));
        ANTEIKU_CHECK(!valid_path("a//b"));
        ANTEIKU_CHECK(!valid_path("a b"));
        ANTEIKU_CHECK(!valid_path("a/ü"));
        ANTEIKU_CHECK(valid_path(std::string(256, 'x')));
        ANTEIKU_CHECK(!valid_path(std::string(257, 'x')));
    }

    void test_rules()
    {
        auto rules = parse_rules(R"({"defaultAccess":"players","paths":{"a":"public","a/b":"server","c/d":"shared","e":"moon"}})");

        ANTEIKU_CHECK(rules.access_of("x") == Access::Players);
        ANTEIKU_CHECK(rules.access_of("a") == Access::Public);
        ANTEIKU_CHECK(rules.access_of("a/z") == Access::Public);
        ANTEIKU_CHECK(rules.access_of("a/b") == Access::Server);
        ANTEIKU_CHECK(rules.access_of("a/b/c") == Access::Server);
        ANTEIKU_CHECK(rules.access_of("ab") == Access::Players);
        ANTEIKU_CHECK(rules.access_of("a-b") == Access::Players);
        ANTEIKU_CHECK(rules.access_of("c") == Access::Players);
        ANTEIKU_CHECK(rules.access_of("e") == Access::Public);
        ANTEIKU_CHECK(parse_rules("nonsense").access_of("x") == Access::Public);
        ANTEIKU_CHECK(parse_rules("{}").access_of("x") == Access::Public);
    }

    void test_frames()
    {
        // The example of RFC 6455
        ANTEIKU_CHECK(socket_accept_key("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");

        Frame frame;

        ANTEIKU_CHECK(read_frame(masked(0x81, "hello"), frame) == FrameStatus::Done);
        ANTEIKU_CHECK(frame.payload == "hello" && frame.opcode == Opcode::Text && frame.last && frame.consumed == 11);

        std::string longer(1000, 'y');

        ANTEIKU_CHECK(read_frame(masked(0x01, longer), frame) == FrameStatus::Done);
        ANTEIKU_CHECK(frame.payload == longer && !frame.last);

        // Every cut gives incomplete, never a wrong frame
        std::string whole = masked(0x81, longer);

        for (std::size_t size = 0; size < whole.size(); size++)
        {
            ANTEIKU_CHECK(read_frame(std::string_view(whole).substr(0, size), frame) == FrameStatus::Incomplete);
        }

        ANTEIKU_CHECK(read_frame(std::string("\x81\x05hello", 7), frame) == FrameStatus::Invalid);        // No mask
        ANTEIKU_CHECK(read_frame(masked(0xc1, "x"), frame) == FrameStatus::Invalid);                       // Reserved bit
        ANTEIKU_CHECK(read_frame(masked(0x83, "x"), frame) == FrameStatus::Invalid);                       // Unknown opcode
        ANTEIKU_CHECK(read_frame(masked(0x09, "x"), frame) == FrameStatus::Invalid);                       // Control in two frames
        ANTEIKU_CHECK(read_frame(masked(0x89, std::string(126, 'x')), frame) == FrameStatus::Invalid);     // Long control
        ANTEIKU_CHECK(read_frame(masked(0x81, std::string(16 * 1024 + 1, 'x')), frame) == FrameStatus::Invalid);

        // A huge size must not pass the checks by overflowing
        ANTEIKU_CHECK(read_frame(std::string("\x81\xff\xff\xff\xff\xff\xff\xff\xff\xff", 10), frame) == FrameStatus::Invalid);

        ANTEIKU_CHECK(make_frame(Opcode::Text, "hi") == std::string("\x81\x02hi", 4));
        ANTEIKU_CHECK(make_frame(Opcode::Text, std::string(300, 'x')).substr(0, 4) == std::string("\x81\x7e\x01\x2c", 4));
        ANTEIKU_CHECK(make_frame(Opcode::Text, std::string(70000, 'x')).size() == 70010);
    }

    void test_hub()
    {
        Hub hub;
        std::vector<std::string> heard;
        auto channel = hub.channel("game", [&heard](const std::string &text, bool) { heard.push_back(text); });

        ANTEIKU_CHECK(channel->subscribe("events"));
        ANTEIKU_CHECK(channel->subscribe("events/summer"));
        ANTEIKU_CHECK(channel->subscribe(""));

        hub.publish("game", "events/summer/bonus", Reader::Anyone, "1");
        ANTEIKU_CHECK(heard.size() == 1); // Three listens, one event

        channel->unsubscribe("");
        hub.publish("game", "eventsnew", Reader::Anyone, "2");
        hub.publish("game", "events-old", Reader::Anyone, "3");
        hub.publish("other", "events", Reader::Anyone, "4");
        ANTEIKU_CHECK(heard.size() == 1);

        hub.publish("game", "events", Reader::Players, "5");
        ANTEIKU_CHECK(heard.size() == 1);

        channel->set_player(true);
        hub.publish("game", "events", Reader::Players, "6");
        hub.publish("game", "events", Reader::Nobody, "7");
        ANTEIKU_CHECK(heard.size() == 2 && heard.back() == "6");

        channel->set_player(false);
        hub.publish("game", "events", Reader::Players, "8");
        ANTEIKU_CHECK(heard.size() == 2);

        channel->clear();
        hub.publish("game", "events", Reader::Anyone, "9");
        ANTEIKU_CHECK(heard.size() == 2);

        for (int index = 0; index < 32; index++)
        {
            ANTEIKU_CHECK(channel->subscribe("path/" + std::to_string(index)));
        }

        ANTEIKU_CHECK(channel->subscribe("path/0"));
        ANTEIKU_CHECK(!channel->subscribe("path/32"));

        channel.reset();
        hub.publish("game", "path/0", Reader::Anyone, "10");
        ANTEIKU_CHECK(heard.size() == 2);
    }

    // Channels come and go while changes fly, the sanitizers read this one
    void test_hub_threads()
    {
        Hub hub;
        std::atomic<int> heard = 0;
        std::vector<std::jthread> threads;

        for (int index = 0; index < 4; index++)
        {
            threads.emplace_back([&hub, &heard]
            {
                for (int round = 0; round < 2000; round++)
                {
                    auto channel = hub.channel("game", [&heard](const std::string &, bool) { heard++; });

                    channel->subscribe("a");
                    hub.publish("game", "a/b", Reader::Anyone, "x");
                }
            });
        }

        threads.clear();

        ANTEIKU_CHECK(heard >= 8000);
    }
} // namespace

int main()
{
    test_paths();
    test_rules();
    test_frames();
    test_hub();
    test_hub_threads();
}
