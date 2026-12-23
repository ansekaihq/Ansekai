#include "ansekai/limits/limits.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <format>
#include <cstdlib>

using ansekai::limits::Clock;
using ansekai::limits::Limiter;
using ansekai::limits::network_contains;
using ansekai::limits::parse_policy;
using ansekai::limits::Policy;
using ansekai::limits::Scope;
using json = nlohmann::json;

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
    Clock::time_point at(double seconds)
    {
        return Clock::time_point(std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds)));
    }

    void networks_match()
    {
        ANSEKAI_CHECK(network_contains("10.0.0.0/8", "10.200.1.2"));
        ANSEKAI_CHECK(!network_contains("10.0.0.0/8", "11.0.0.1"));
        ANSEKAI_CHECK(network_contains("192.168.1.128/25", "192.168.1.200"));
        ANSEKAI_CHECK(!network_contains("192.168.1.128/25", "192.168.1.100"));
        ANSEKAI_CHECK(network_contains("1.2.3.4", "1.2.3.4"));
        ANSEKAI_CHECK(!network_contains("1.2.3.4", "1.2.3.5"));
        ANSEKAI_CHECK(network_contains("0.0.0.0/0", "8.8.8.8"));
        ANSEKAI_CHECK(network_contains("2001:db8::/32", "2001:db8:1::5"));
        ANSEKAI_CHECK(!network_contains("2001:db8::/32", "2001:db9::1"));
        ANSEKAI_CHECK(network_contains("1.2.3.0/24", "::ffff:1.2.3.9"));
        ANSEKAI_CHECK(!network_contains("10.0.0.0/8", "::1"));
        ANSEKAI_CHECK(!network_contains("10.0.0.0/8", "not an ip"));
    }

    void bad_policies_are_refused()
    {
        auto rule = [](const char *scope, int window, int max, int block)
        {
            return json{{"rules", {{{"scope", scope}, {"windowSeconds", window}, {"maxRequests", max}, {"blockSeconds", block}}}}};
        };

        ANSEKAI_CHECK(parse_policy(rule("ip", 60, 10, 0)).has_value());
        ANSEKAI_CHECK(!parse_policy(rule("moon", 60, 10, 0)).has_value());
        ANSEKAI_CHECK(!parse_policy(rule("ip", 0, 10, 0)).has_value());
        ANSEKAI_CHECK(!parse_policy(rule("ip", 60, 0, 0)).has_value());
        ANSEKAI_CHECK(!parse_policy(rule("ip", 60, 10, -1)).has_value());
        ANSEKAI_CHECK(!parse_policy(json{{"allow", {"999.1.1.1"}}}).has_value());
        ANSEKAI_CHECK(!parse_policy(json{{"block", {"10.0.0.0/33"}}}).has_value());
        ANSEKAI_CHECK(!parse_policy(json{{"block", {"10.0.0.0/"}}}).has_value());
        ANSEKAI_CHECK(!parse_policy(json::array()).has_value());
        ANSEKAI_CHECK(parse_policy(json{{"allow", {"10.0.0.0/8", "::1"}}}).has_value());
    }

    void block_time_is_kept()
    {
        Limiter limiter;
        Policy policy{{{Scope::SameIp, 10, 3, 60}}, {}, {}};

        for (int index = 0; index < 3; index++)
        {
            ANSEKAI_CHECK(limiter.check("game", policy, "1.1.1.1", at(100.0)).status == 0);
        }

        auto verdict = limiter.check("game", policy, "1.1.1.1", at(100.1));

        ANSEKAI_CHECK(verdict.status == 429 && verdict.retry_after == 60);

        // The window is long over but the block isn't
        ANSEKAI_CHECK(limiter.check("game", policy, "1.1.1.1", at(150.0)).retry_after == 11);
        ANSEKAI_CHECK(limiter.check("game", policy, "1.1.1.1", at(161.0)).status == 0);
    }

    void scopes_count_differently()
    {
        Limiter limiter;
        Policy same{{{Scope::SameIp, 10, 1, 0}}, {}, {}};
        Policy any{{{Scope::AnyIp, 10, 1, 0}}, {}, {}};

        ANSEKAI_CHECK(limiter.check("same", same, "1.1.1.1", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("same", same, "2.2.2.2", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("same", same, "1.1.1.1", at(100.0)).status == 429);

        ANSEKAI_CHECK(limiter.check("any", any, "1.1.1.1", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("any", any, "2.2.2.2", at(100.0)).status == 429);

        // A line of IPv6 has a whole /64, its addresses count as one; another /64 and IPv4 in IPv6 count apart
        ANSEKAI_CHECK(limiter.check("six", same, "2001:db8:1:2::1", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("six", same, "2001:db8:1:2:ffff::9", at(100.0)).status == 429);
        ANSEKAI_CHECK(limiter.check("six", same, "2001:db8:1:3::1", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("six", same, "::ffff:1.1.1.1", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("six", same, "1.1.1.1", at(100.0)).status == 429);
    }

    void games_do_not_share_counts()
    {
        Limiter limiter;
        Policy policy{{{Scope::AnyIp, 10, 1, 0}}, {}, {}};

        ANSEKAI_CHECK(limiter.check("first", policy, "1.1.1.1", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("second", policy, "1.1.1.1", at(100.0)).status == 0);
    }

    void the_window_slides()
    {
        Limiter limiter;
        Policy policy{{{Scope::SameIp, 10, 4, 0}}, {}, {}};

        for (int index = 0; index < 4; index++)
        {
            ANSEKAI_CHECK(limiter.check("game", policy, "1.1.1.1", at(109.0)).status == 0);
        }

        // Just past the edge of the bucket the old requests still count, a burst can't double the limit
        ANSEKAI_CHECK(limiter.check("game", policy, "1.1.1.1", at(110.5)).status == 429);
        ANSEKAI_CHECK(limiter.check("game", policy, "1.1.1.1", at(117.0)).status == 0);
    }

    void lists_win_over_rules()
    {
        Limiter limiter;
        Policy allow{{}, {"10.0.0.0/8"}, {}};
        Policy block{{}, {"10.0.0.0/8"}, {"10.0.0.5"}};

        ANSEKAI_CHECK(limiter.check("game", allow, "10.1.1.1").status == 0);

        auto verdict = limiter.check("game", allow, "11.1.1.1");

        ANSEKAI_CHECK(verdict.status == 403 && std::string_view(verdict.code) == "ip_blocked");
        ANSEKAI_CHECK(limiter.check("game", block, "10.0.0.5").status == 403);
        ANSEKAI_CHECK(limiter.check("game", block, "10.0.0.6").status == 0);
    }

    // Millions of new addresses fill every table: what goes is what wasn't seen longest, a block and a count in use stay
    void a_flood_keeps_blocks()
    {
        Limiter limiter;
        Policy policy{{{Scope::SameIp, 3600, 3, 3600}}, {}, {}};
        Policy guesses{{{Scope::SameIp, 3600, 352, 3600}}, {}, {}};

        for (int index = 0; index < 4; index++)
        {
            limiter.check("login", policy, "9.9.9.9", at(100.0));
        }

        ANSEKAI_CHECK(limiter.check("login", policy, "9.9.9.9", at(100.0)).status == 429);
        ANSEKAI_CHECK(limiter.check("login", guesses, "8.8.8.8", at(100.0)).status == 0);
        ANSEKAI_CHECK(limiter.check("login", guesses, "8.8.8.8", at(100.0)).status == 0);

        for (int index = 0; index < 3500000; index++)
        {
            double now = 100.0 + index * 0.0005;

            limiter.check("login", policy, std::format("{}.{}.{}.{}", 10 + index / 16777216, index / 65536 % 256, index / 256 % 256, index % 256), at(now));

            // A guesser keeps its own count busy the whole time, 350 more of its 352
            if (index % 10000 == 0)
            {
                ANSEKAI_CHECK(limiter.check("login", guesses, "8.8.8.8", at(now)).status == 0);
            }
        }

        ANSEKAI_CHECK(limiter.check("login", policy, "9.9.9.9", at(1900.0)).status == 429);
        ANSEKAI_CHECK(limiter.check("login", guesses, "8.8.8.8", at(1900.0)).status == 429);
    }

    void guesses_count_the_wrong_ones()
    {
        // Ten from one address and fifty from all in a quarter of an hour, then three from each
        ansekai::limits::Guesses guesses(900, 10, 50, 3);

        for (int index = 0; index < 100; index++)
        {
            auto taken = guesses.take("ada", "10.0.0.1", at(1000));

            ANSEKAI_CHECK(taken.wait == 0);
            guesses.give_back("ada", "10.0.0.1", taken, at(1000));
        }

        for (int index = 0; index < 10; index++)
        {
            ANSEKAI_CHECK(guesses.take("ada", "10.0.0.1", at(1001)).wait == 0);
        }

        ANSEKAI_CHECK(guesses.take("ada", "10.0.0.1", at(1002)).wait == 900);
        ANSEKAI_CHECK(guesses.take("ada", "10.0.0.2", at(1002)).wait == 0);
        ANSEKAI_CHECK(guesses.take("eve", "10.0.0.1", at(1002)).wait == 0);

        for (int index = 0; index < 39; index++)
        {
            ANSEKAI_CHECK(guesses.take("ada", "10.0.1." + std::to_string(index), at(1003)).wait == 0);
        }

        // The account got its fifty: an address that never tried has three left, whatever the others did
        ANSEKAI_CHECK(guesses.take("ada", "10.0.2.1", at(1004)).wait == 0);
        ANSEKAI_CHECK(guesses.take("ada", "10.0.2.1", at(1004)).wait == 0);
        ANSEKAI_CHECK(guesses.take("ada", "10.0.2.1", at(1004)).wait == 0);
        ANSEKAI_CHECK(guesses.take("ada", "10.0.2.1", at(1004)).wait > 0);

        // The owner signs in from an address of its own again and again, and the strangers still have only their three
        for (int index = 0; index < 20; index++)
        {
            auto taken = guesses.take("ada", "10.0.3.1", at(1005));

            ANSEKAI_CHECK(taken.wait == 0 && taken.few);
            guesses.give_back("ada", "10.0.3.1", taken, at(1005));
        }

        ANSEKAI_CHECK(guesses.take("ada", "10.0.2.2", at(1006)).few);
    }

    void lines_are_wide()
    {
        ANSEKAI_CHECK(ansekai::limits::line_of("2001:db8:1:2::5") == ansekai::limits::line_of("2001:db8:1:ffff::9"));
        ANSEKAI_CHECK(ansekai::limits::line_of("2001:db8:1::5") != ansekai::limits::line_of("2001:db8:2::5"));
        ANSEKAI_CHECK(ansekai::limits::line_of("10.0.0.1") == "10.0.0.1");
    }
} // namespace

int main()
{
    networks_match();
    bad_policies_are_refused();
    block_time_is_kept();
    scopes_count_differently();
    games_do_not_share_counts();
    the_window_slides();
    lists_win_over_rules();
    a_flood_keeps_blocks();
    guesses_count_the_wrong_ones();
    lines_are_wide();
}
