#include "ansekai/http/websocket.hpp"
#include "ansekai/realtime/hub.hpp"
#include "ansekai/realtime/realtime.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using ansekai::http::Frame;
using ansekai::http::FrameStatus;
using ansekai::http::make_frame;
using ansekai::http::Opcode;
using ansekai::http::read_frame;
using ansekai::http::socket_accept_key;
using ansekai::realtime::Access;
using ansekai::realtime::Hub;
using ansekai::realtime::parse_rules;
using ansekai::realtime::Reader;
using ansekai::realtime::valid_path;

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
        ANSEKAI_CHECK(valid_path("config/version"));
        ANSEKAI_CHECK(valid_path("a.b:c-d_e/1"));
        ANSEKAI_CHECK(!valid_path(""));
        ANSEKAI_CHECK(!valid_path("/a"));
        ANSEKAI_CHECK(!valid_path("a/"));
        ANSEKAI_CHECK(!valid_path("a//b"));
        ANSEKAI_CHECK(!valid_path("a b"));
        ANSEKAI_CHECK(!valid_path("a/ü"));
        ANSEKAI_CHECK(valid_path(std::string(256, 'x')));
        ANSEKAI_CHECK(!valid_path(std::string(257, 'x')));
    }

    void test_rules()
    {
        auto rules = parse_rules(R"({"defaultAccess":"players","paths":{"a":"public","a/b":"server","c/d":"shared","e":"moon"}})");

        ANSEKAI_CHECK(rules.access_of("x") == Access::Players);
        ANSEKAI_CHECK(rules.access_of("a") == Access::Public);
        ANSEKAI_CHECK(rules.access_of("a/z") == Access::Public);
        ANSEKAI_CHECK(rules.access_of("a/b") == Access::Server);
        ANSEKAI_CHECK(rules.access_of("a/b/c") == Access::Server);
        ANSEKAI_CHECK(rules.access_of("ab") == Access::Players);
        ANSEKAI_CHECK(rules.access_of("a-b") == Access::Players);
        ANSEKAI_CHECK(rules.access_of("c") == Access::Players);
        ANSEKAI_CHECK(rules.access_of("e") == Access::Public);
        ANSEKAI_CHECK(parse_rules("nonsense").access_of("x") == Access::Public);
        ANSEKAI_CHECK(parse_rules("{}").access_of("x") == Access::Public);
    }

    void test_frames()
    {
        // The example of RFC 6455
        ANSEKAI_CHECK(socket_accept_key("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");

        Frame frame;

        ANSEKAI_CHECK(read_frame(masked(0x81, "hello"), frame) == FrameStatus::Done);
        ANSEKAI_CHECK(frame.payload == "hello" && frame.opcode == Opcode::Text && frame.last && frame.consumed == 11);

        std::string longer(1000, 'y');

        ANSEKAI_CHECK(read_frame(masked(0x01, longer), frame) == FrameStatus::Done);
        ANSEKAI_CHECK(frame.payload == longer && !frame.last);

        // Every cut gives incomplete, never a wrong frame
        std::string whole = masked(0x81, longer);

        for (std::size_t size = 0; size < whole.size(); size++)
        {
            ANSEKAI_CHECK(read_frame(std::string_view(whole).substr(0, size), frame) == FrameStatus::Incomplete);
        }

        ANSEKAI_CHECK(read_frame(std::string("\x81\x05hello", 7), frame) == FrameStatus::Invalid);        // No mask
        ANSEKAI_CHECK(read_frame(masked(0xc1, "x"), frame) == FrameStatus::Invalid);                       // Reserved bit
        ANSEKAI_CHECK(read_frame(masked(0x83, "x"), frame) == FrameStatus::Invalid);                       // Unknown opcode
        ANSEKAI_CHECK(read_frame(masked(0x09, "x"), frame) == FrameStatus::Invalid);                       // Control in two frames
        ANSEKAI_CHECK(read_frame(masked(0x89, std::string(126, 'x')), frame) == FrameStatus::Invalid);     // Long control
        ANSEKAI_CHECK(read_frame(masked(0x81, std::string(16 * 1024 + 1, 'x')), frame) == FrameStatus::Invalid);

        // A huge size must not pass the checks by overflowing
        ANSEKAI_CHECK(read_frame(std::string("\x81\xff\xff\xff\xff\xff\xff\xff\xff\xff", 10), frame) == FrameStatus::Invalid);

        ANSEKAI_CHECK(make_frame(Opcode::Text, "hi") == std::string("\x81\x02hi", 4));
        ANSEKAI_CHECK(make_frame(Opcode::Text, std::string(300, 'x')).substr(0, 4) == std::string("\x81\x7e\x01\x2c", 4));
        ANSEKAI_CHECK(make_frame(Opcode::Text, std::string(70000, 'x')).size() == 70010);
    }

    void test_hub()
    {
        Hub hub;
        std::vector<std::string> heard;
        auto channel = hub.channel("game", [&heard](const std::string &text, bool) { heard.push_back(text); });

        ANSEKAI_CHECK(channel->subscribe("events"));
        ANSEKAI_CHECK(channel->subscribe("events/summer"));
        ANSEKAI_CHECK(channel->subscribe(""));

        hub.publish("game", "events/summer/bonus", Reader::Anyone, "1");
        ANSEKAI_CHECK(heard.size() == 1); // Three listens, one event

        channel->unsubscribe("");
        hub.publish("game", "eventsnew", Reader::Anyone, "2");
        hub.publish("game", "events-old", Reader::Anyone, "3");
        hub.publish("other", "events", Reader::Anyone, "4");
        ANSEKAI_CHECK(heard.size() == 1);

        hub.publish("game", "events", Reader::Players, "5");
        ANSEKAI_CHECK(heard.size() == 1);

        channel->set_player(true);
        hub.publish("game", "events", Reader::Players, "6");
        hub.publish("game", "events", Reader::Nobody, "7");
        ANSEKAI_CHECK(heard.size() == 2 && heard.back() == "6");

        channel->set_player(false);
        hub.publish("game", "events", Reader::Players, "8");
        ANSEKAI_CHECK(heard.size() == 2);

        channel->clear();
        hub.publish("game", "events", Reader::Anyone, "9");
        ANSEKAI_CHECK(heard.size() == 2);

        for (int index = 0; index < 32; index++)
        {
            ANSEKAI_CHECK(channel->subscribe("path/" + std::to_string(index)));
        }

        ANSEKAI_CHECK(channel->subscribe("path/0"));
        ANSEKAI_CHECK(!channel->subscribe("path/32"));

        channel.reset();
        hub.publish("game", "path/0", Reader::Anyone, "10");
        ANSEKAI_CHECK(heard.size() == 2);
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

        ANSEKAI_CHECK(heard >= 8000);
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
