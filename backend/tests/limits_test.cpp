#include "anteiku/limits/limits.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>

using anteiku::limits::Clock;
using anteiku::limits::Limiter;
using anteiku::limits::network_contains;
using anteiku::limits::parse_policy;
using anteiku::limits::Policy;
using anteiku::limits::Scope;
using json = nlohmann::json;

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
    Clock::time_point at(double seconds)
    {
        return Clock::time_point(std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds)));
    }

    void networks_match()
    {
        ANTEIKU_CHECK(network_contains("10.0.0.0/8", "10.200.1.2"));
        ANTEIKU_CHECK(!network_contains("10.0.0.0/8", "11.0.0.1"));
        ANTEIKU_CHECK(network_contains("192.168.1.128/25", "192.168.1.200"));
        ANTEIKU_CHECK(!network_contains("192.168.1.128/25", "192.168.1.100"));
        ANTEIKU_CHECK(network_contains("1.2.3.4", "1.2.3.4"));
        ANTEIKU_CHECK(!network_contains("1.2.3.4", "1.2.3.5"));
        ANTEIKU_CHECK(network_contains("0.0.0.0/0", "8.8.8.8"));
        ANTEIKU_CHECK(network_contains("2001:db8::/32", "2001:db8:1::5"));
        ANTEIKU_CHECK(!network_contains("2001:db8::/32", "2001:db9::1"));
        ANTEIKU_CHECK(network_contains("1.2.3.0/24", "::ffff:1.2.3.9"));
        ANTEIKU_CHECK(!network_contains("10.0.0.0/8", "::1"));
        ANTEIKU_CHECK(!network_contains("10.0.0.0/8", "not an ip"));
    }

    void bad_policies_are_refused()
    {
        auto rule = [](const char *scope, int window, int max, int block)
        {
            return json{{"rules", {{{"scope", scope}, {"windowSeconds", window}, {"maxRequests", max}, {"blockSeconds", block}}}}};
        };

        ANTEIKU_CHECK(parse_policy(rule("ip", 60, 10, 0)).has_value());
        ANTEIKU_CHECK(!parse_policy(rule("moon", 60, 10, 0)).has_value());
        ANTEIKU_CHECK(!parse_policy(rule("ip", 0, 10, 0)).has_value());
        ANTEIKU_CHECK(!parse_policy(rule("ip", 60, 0, 0)).has_value());
        ANTEIKU_CHECK(!parse_policy(rule("ip", 60, 10, -1)).has_value());
        ANTEIKU_CHECK(!parse_policy(json{{"allow", {"999.1.1.1"}}}).has_value());
        ANTEIKU_CHECK(!parse_policy(json{{"block", {"10.0.0.0/33"}}}).has_value());
        ANTEIKU_CHECK(!parse_policy(json{{"block", {"10.0.0.0/"}}}).has_value());
        ANTEIKU_CHECK(!parse_policy(json::array()).has_value());
        ANTEIKU_CHECK(parse_policy(json{{"allow", {"10.0.0.0/8", "::1"}}}).has_value());
    }

    void block_time_is_kept()
    {
        Limiter limiter;
        Policy policy{{{Scope::SameIp, 10, 3, 60}}, {}, {}};

        for (int index = 0; index < 3; index++)
        {
            ANTEIKU_CHECK(limiter.check("game", policy, "1.1.1.1", at(100.0)).status == 0);
        }

        auto verdict = limiter.check("game", policy, "1.1.1.1", at(100.1));

        ANTEIKU_CHECK(verdict.status == 429 && verdict.retry_after == 60);

        // The window is long over but the block isn't
        ANTEIKU_CHECK(limiter.check("game", policy, "1.1.1.1", at(150.0)).retry_after == 11);
        ANTEIKU_CHECK(limiter.check("game", policy, "1.1.1.1", at(161.0)).status == 0);
    }

    void scopes_count_differently()
    {
        Limiter limiter;
        Policy same{{{Scope::SameIp, 10, 1, 0}}, {}, {}};
        Policy any{{{Scope::AnyIp, 10, 1, 0}}, {}, {}};

        ANTEIKU_CHECK(limiter.check("same", same, "1.1.1.1", at(100.0)).status == 0);
        ANTEIKU_CHECK(limiter.check("same", same, "2.2.2.2", at(100.0)).status == 0);
        ANTEIKU_CHECK(limiter.check("same", same, "1.1.1.1", at(100.0)).status == 429);

        ANTEIKU_CHECK(limiter.check("any", any, "1.1.1.1", at(100.0)).status == 0);
        ANTEIKU_CHECK(limiter.check("any", any, "2.2.2.2", at(100.0)).status == 429);
    }

    void games_do_not_share_counts()
    {
        Limiter limiter;
        Policy policy{{{Scope::AnyIp, 10, 1, 0}}, {}, {}};

        ANTEIKU_CHECK(limiter.check("first", policy, "1.1.1.1", at(100.0)).status == 0);
        ANTEIKU_CHECK(limiter.check("second", policy, "1.1.1.1", at(100.0)).status == 0);
    }

    void the_window_slides()
    {
        Limiter limiter;
        Policy policy{{{Scope::SameIp, 10, 4, 0}}, {}, {}};

        for (int index = 0; index < 4; index++)
        {
            ANTEIKU_CHECK(limiter.check("game", policy, "1.1.1.1", at(109.0)).status == 0);
        }

        // Just past the edge of the bucket the old requests still count, a burst can't double the limit
        ANTEIKU_CHECK(limiter.check("game", policy, "1.1.1.1", at(110.5)).status == 429);
        ANTEIKU_CHECK(limiter.check("game", policy, "1.1.1.1", at(117.0)).status == 0);
    }

    void lists_win_over_rules()
    {
        Limiter limiter;
        Policy allow{{}, {"10.0.0.0/8"}, {}};
        Policy block{{}, {"10.0.0.0/8"}, {"10.0.0.5"}};

        ANTEIKU_CHECK(limiter.check("game", allow, "10.1.1.1").status == 0);

        auto verdict = limiter.check("game", allow, "11.1.1.1");

        ANTEIKU_CHECK(verdict.status == 403 && std::string_view(verdict.code) == "ip_blocked");
        ANTEIKU_CHECK(limiter.check("game", block, "10.0.0.5").status == 403);
        ANTEIKU_CHECK(limiter.check("game", block, "10.0.0.6").status == 0);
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
}
