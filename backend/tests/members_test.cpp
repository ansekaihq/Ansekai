#include "ansekai/http/collect.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/sockets.hpp"

#include <nlohmann/json.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

using ansekai::http::Collected;
using ansekai::http::Response;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace homes = ansekai::network::homes;
namespace sockets = ansekai::network::sockets;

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
    // Two ends of one connection
    struct Pair
    {
        Pair()
        {
            ANSEKAI_CHECK(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) == 0);
        }

        ~Pair()
        {
            ::close(ends[0]);
            ::close(ends[1]);
        }

        int ends[2];
    };

    // Run something and tell how long it took
    template <typename Work>
    Clock::duration timed(Work work)
    {
        auto started = Clock::now();

        work();

        return Clock::now() - started;
    }

    // A member that stops reading holds a call only as long as the call may take
    void writes_end_in_time()
    {
        Pair pair;
        std::string big(16 * 1024 * 1024, 'x');
        bool written = true;

        auto took = timed([&] { written = sockets::write_all(pair.ends[0], big, Clock::now() + 300ms); });

        ANSEKAI_CHECK(!written && took >= 250ms && took < 3s);
    }

    // One that takes a byte now and then doesn't make the time longer
    void slow_readers_end_too()
    {
        Pair pair;
        std::string big(16 * 1024 * 1024, 'x');
        bool written = true;
        std::jthread reader([&pair](std::stop_token stop)
        {
            char some[4096];

            while (!stop.stop_requested())
            {
                [[maybe_unused]] auto got = ::recv(pair.ends[1], some, sizeof(some), MSG_DONTWAIT);
                std::this_thread::sleep_for(20ms);
            }
        });

        auto took = timed([&] { written = sockets::write_all(pair.ends[0], big, Clock::now() + 500ms); });

        ANSEKAI_CHECK(!written && took < 3s);
    }

    // The other side goes away in the middle of a call, and everything arrives when it doesn't
    void writes_break_and_arrive()
    {
        std::string big(8 * 1024 * 1024, 'x');

        {
            Pair pair;
            std::thread leaver([&pair]
            {
                std::this_thread::sleep_for(50ms);
                ::shutdown(pair.ends[1], SHUT_RDWR);
            });
            bool written = true;
            auto took = timed([&] { written = sockets::write_all(pair.ends[0], big, Clock::now() + 10s); });

            leaver.join();
            ANSEKAI_CHECK(!written && took < 3s);
        }

        Pair pair;
        std::string got(big.size(), '\0');
        bool read = false;
        std::thread reader([&] { read = sockets::read_all(pair.ends[1], got.data(), got.size()); });

        ANSEKAI_CHECK(sockets::write_all(pair.ends[0], big, Clock::now() + 10s));
        reader.join();
        ANSEKAI_CHECK(read && got == big);
    }

    // A hello that comes byte by byte ends with its time, one that ends early is no hello
    void reads_end_in_time()
    {
        Pair pair;
        std::jthread writer([&pair](std::stop_token stop)
        {
            while (!stop.stop_requested() && ::send(pair.ends[1], "x", 1, MSG_NOSIGNAL) == 1)
            {
                std::this_thread::sleep_for(20ms);
            }
        });
        std::string hello(1000, '\0');
        bool read = true;
        auto took = timed([&] { read = sockets::read_all(pair.ends[0], hello.data(), hello.size(), Clock::now() + 300ms); });

        ANSEKAI_CHECK(!read && took >= 250ms && took < 3s);

        Pair quiet;

        took = timed([&] { read = sockets::read_all(quiet.ends[0], hello.data(), hello.size(), Clock::now() + 200ms); });
        ANSEKAI_CHECK(!read && took < 3s);

        ANSEKAI_CHECK(::send(quiet.ends[1], "half", 4, 0) == 4);
        ::shutdown(quiet.ends[1], SHUT_RDWR);
        ANSEKAI_CHECK(!sockets::read_all(quiet.ends[0], hello.data(), 10, Clock::now() + 5s));
    }

    // Connecting takes an address or a name, and a port that nobody listens on ends at once
    void connects()
    {
        int listener = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in address{};
        socklen_t size = sizeof(address);

        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ANSEKAI_CHECK(::bind(listener, reinterpret_cast<sockaddr *>(&address), size) == 0 && ::listen(listener, 4) == 0);
        ANSEKAI_CHECK(::getsockname(listener, reinterpret_cast<sockaddr *>(&address), &size) == 0);

        uint16_t port = ntohs(address.sin_port);

        for (const char *host : {"127.0.0.1", "localhost"})
        {
            int fd = sockets::connect(host, port, Clock::now() + 5s);

            ANSEKAI_CHECK(fd >= 0);
            ::close(fd);
        }

        ::close(listener);

        auto took = timed([&] { ANSEKAI_CHECK(sockets::connect("127.0.0.1", port, Clock::now() + 5s) == -1); });

        ANSEKAI_CHECK(took < 3s);
        ANSEKAI_CHECK(sockets::lookup("::1", 7, SOCK_DGRAM).get()->size() == 1);
        ANSEKAI_CHECK(sockets::lookup("127.0.0.1", 7, SOCK_DGRAM, AF_INET6).get().value_or(std::vector<sockets::Address>()).empty());
    }

    // An answer past the limit ends the transfer
    void answers_have_a_limit()
    {
        Collected answer{.limit = 10};
        char some[] = "0123456789";

        ANSEKAI_CHECK(ansekai::http::collect(some, 1, 6, &answer) == 6);
        ANSEKAI_CHECK(ansekai::http::collect(some, 1, 4, &answer) == 4);
        ANSEKAI_CHECK(ansekai::http::collect(some, 1, 1, &answer) == 0 && answer.body == "0123450123");
    }

    // Nothing in a header starts another one, the type of a body neither
    void headers_stay_one_line()
    {
        Response response{.content_type = "text/plain\r\nSet-Cookie: session=x", .body = "x", .headers = {{"Location", "/a\r\nX-Other: y"}}};
        std::string head = ansekai::http::response_head(response, true);

        ANSEKAI_CHECK(!head.contains("\r\nSet-Cookie") && !head.contains("\r\nX-Other") && head.contains("Content-Type: text/plain  Set-Cookie: session=x\r\n"));
    }

    // A few calls without an answer and a member rests, after its rest one more is enough
    void members_rest()
    {
        homes::asked("one", false);
        homes::asked("one", false);
        ANSEKAI_CHECK(homes::may_ask("one"));
        homes::asked("one", true);
        homes::asked("one", false);
        homes::asked("one", false);
        ANSEKAI_CHECK(homes::may_ask("one"));
        homes::asked("one", false);
        ANSEKAI_CHECK(!homes::may_ask("one") && homes::may_ask("two"));
        homes::asked("one", true);
        ANSEKAI_CHECK(homes::may_ask("one"));
    }

    // An older main never knew the routes of now, the text of a build says so: its version, and the number of its release behind it
    void older_builds()
    {
        using ansekai::network::protocol::is_older;

        ANSEKAI_CHECK(is_older("1.25.1", "1.26.0") && is_older("1.9.0 \u00b7 release 80", "1.10.0 \u00b7 release 7") && is_older("1.25", "1.25.1"));
        ANSEKAI_CHECK(!is_older("1.26.0", "1.26.0") && !is_older("1.26.0 \u00b7 release 3", "1.26.0 \u00b7 release 4") && !is_older("2.0.0", "1.26.0"));

        // What a member says of itself may be anything
        for (const char *nothing : {"", " ", "x", ".", "-1.0", "99999999999999999999.1", "release 5"})
        {
            ANSEKAI_CHECK(!is_older(nothing, "1.26.0"));
        }
    }

    // A certificate comes from any member: a wrong type in it is no certificate, and a new one is later than the one before whatever the clock says
    void certificates()
    {
        for (const char *field : {"name", "role", "region", "issued", "signature"})
        {
            for (const json &value : {json(5), json(nullptr), json::array({1}), json::object()})
            {
                json certificate = {{"name", "n"}, {"role", "node"}, {"region", "r"}, {"issued", 1}, {"signature", "00"}};

                certificate[field] = value;
                ANSEKAI_CHECK(!ansekai::network::certified(certificate, "n", "node", "r", std::string(64, '0')));
            }
        }

        std::string key(64, '1');
        json before = {{"issued", 4102444800}}; // The year 2100

        ANSEKAI_CHECK(json::parse(ansekai::network::certify(key, "n", "node", "r", "", before))["issued"] == 4102444801);
        ANSEKAI_CHECK(json::parse(ansekai::network::certify(key, "n", "node", "r"))["issued"] < 4102444800);
    }

    // The ports of a member stay open through an outage of the name server, and for a while when its address changes
    void addresses_stay()
    {
        using Set = std::set<std::string>;
        using Names = std::vector<std::string>;

        std::map<std::string, Clock::time_point> seen;
        auto now = Clock::now();
        std::vector<std::string> listed = {"10.0.0.1", "10.0.0.2"};

        ANSEKAI_CHECK((ansekai::network::open_addresses(seen, std::nullopt, listed, now) == Set{"10.0.0.1", "10.0.0.2"}));
        ANSEKAI_CHECK((ansekai::network::open_addresses(seen, Names{"10.0.0.1"}, listed, now) == Set{"10.0.0.1"}));
        ANSEKAI_CHECK((ansekai::network::open_addresses(seen, std::nullopt, listed, now + 1h) == Set{"10.0.0.1"}));
        ANSEKAI_CHECK((ansekai::network::open_addresses(seen, Names{"10.0.0.1"}, listed, now + 1h) == Set{"10.0.0.1"}));
        ANSEKAI_CHECK((ansekai::network::open_addresses(seen, Names{"10.0.0.9"}, listed, now + 1h + 1min) == Set{"10.0.0.1", "10.0.0.9"}));
        ANSEKAI_CHECK((ansekai::network::open_addresses(seen, Names{"10.0.0.9"}, listed, now + 1h + 11min) == Set{"10.0.0.9"}));

        // A name without an address is an answer: its addresses go after a while and it holds no address of another member open
        ANSEKAI_CHECK((ansekai::network::open_addresses(seen, Names(), listed, now + 1h + 12min) == Set{"10.0.0.9"}));
        ANSEKAI_CHECK(ansekai::network::open_addresses(seen, Names(), listed, now + 1h + 30min).empty());

        // A name that leads somewhere else every minute doesn't fill the file, ansekai-firewall takes none that is too long
        std::map<std::string, Clock::time_point> many;

        for (int minute = 0; minute < 9; minute++)
        {
            Names some;

            for (int index = 0; index < 8; index++)
            {
                some.push_back("10.1." + std::to_string(minute) + "." + std::to_string(index));
            }

            auto open = ansekai::network::open_addresses(many, some, {}, now + minute * 1min);

            ANSEKAI_CHECK(open.size() == 8 && open.contains(some.front()));
        }
    }

    // An address a member answered from stays open for a day when its name leads somewhere else, and never because of anything else
    void answers_stay()
    {
        using Set = std::set<std::string>;
        using Names = std::vector<std::string>;
        using ansekai::network::Answered;

        constexpr int64_t kNow = 1'800'000'000;
        constexpr int64_t kHour = 3600;
        std::string key(64, 'a');
        Answered moved = {{"10.0.0.1", kNow - 23 * kHour}, {"10.0.0.2", kNow - 60}};

        // Its name leads to a page that stands in front of it for a while: both places it answered from stay
        ANSEKAI_CHECK((ansekai::network::answering_elsewhere(moved, Names{"192.0.2.1"}) == Set{"10.0.0.1", "10.0.0.2"}));
        ANSEKAI_CHECK((ansekai::network::answering_elsewhere(moved, std::nullopt) == Set{"10.0.0.1", "10.0.0.2"}));

        // It answers where its name leads, whatever else once was its address is closed
        ANSEKAI_CHECK(ansekai::network::answering_elsewhere(moved, Names{"192.0.2.1", "10.0.0.2"}).empty());
        ANSEKAI_CHECK((ansekai::network::answering_elsewhere(moved, Names{"10.0.0.1"}) == Set{"10.0.0.1", "10.0.0.2"}));

        // Two answers in the same second: the one that is somewhere else keeps its place until the next one tells them apart
        ANSEKAI_CHECK((ansekai::network::answering_elsewhere({{"10.0.0.1", kNow}, {"10.0.0.2", kNow}}, Names{"10.0.0.1"}) == Set{"10.0.0.1", "10.0.0.2"}));
        ANSEKAI_CHECK(ansekai::network::answering_elsewhere({}, Names{"10.0.0.1"}).empty() && ansekai::network::answering_elsewhere({}, std::nullopt).empty());

        // The text of the database goes back to the same addresses, only under the key they answered with
        std::string text = ansekai::network::answered_text(moved, key);

        ANSEKAI_CHECK(ansekai::network::answered_from(text, key, kNow) == moved && !text.contains(key));
        ANSEKAI_CHECK(ansekai::network::answered_from(text, std::string(64, 'b'), kNow).empty());
        ANSEKAI_CHECK(ansekai::network::answered_from(text, key, kNow + 2 * kHour).size() == 1);
        ANSEKAI_CHECK(ansekai::network::answered_from(text, key, kNow + 25 * kHour).empty());

        // An old copy of a database whose clock was ahead opens nothing, and only the last few of a member stay
        ANSEKAI_CHECK(ansekai::network::answered_from(text, key, kNow - 30 * kHour).empty());

        Answered many;

        for (int index = 0; index < 300; index++)
        {
            many["10.2." + std::to_string(index / 100) + "." + std::to_string(index % 100)] = kNow - index;
        }

        ansekai::network::trim_answered(many, kNow);
        ANSEKAI_CHECK(many.size() == 4 && many.contains("10.2.0.0") && many.contains("10.2.0.3"));

        // Lines of a file for root: what isn't an ip doesn't come out of the text, however it got in
        json broken = json::parse(text);

        broken["at"] = {{"0.0.0.0/0", kNow}, {"10.0.0.7\n0.0.0.0/0", kNow}, {"10.0.0.8", "now"}, {"", kNow}, {"2001:db8::7", kNow}};
        ANSEKAI_CHECK((ansekai::network::answered_from(broken.dump(), key, kNow) == Answered{{"2001:db8::7", kNow}}));

        for (const char *nothing : {"", "{}", "[]", "null", R"({"key": 5, "at": {}})", R"({"at": {"10.0.0.1": 1800000000}})"})
        {
            ANSEKAI_CHECK(ansekai::network::answered_from(nothing, key, kNow).empty());
        }

        ANSEKAI_CHECK(ansekai::network::plain_ip("::ffff:10.0.0.1") == "10.0.0.1" && ansekai::network::plain_ip("2001:db8::7") == "2001:db8::7" && ansekai::network::plain_ip("10.0.0.1") == "10.0.0.1");
    }
} // namespace

int main()
{
    writes_end_in_time();
    slow_readers_end_too();
    writes_break_and_arrive();
    reads_end_in_time();
    connects();
    answers_have_a_limit();
    headers_stay_one_line();
    members_rest();
    older_builds();
    certificates();
    addresses_stay();
    answers_stay();

    std::puts("members tests passed");
}
