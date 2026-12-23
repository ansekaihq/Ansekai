#include "ansekai/limits/limits.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <random>

/**
 * Usings
 */
using ansekai::limits::Clock;
using ansekai::limits::Guesses;
using ansekai::limits::Limiter;
using ansekai::limits::Policy;
using ansekai::limits::Rule;
using ansekai::limits::Scope;
using ansekai::limits::Verdict;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxRules = 10;
constexpr std::size_t kMaxNetworks = 100;
constexpr int kMaxWindow = 7 * 24 * 60 * 60;
constexpr int kMaxBlock = 30 * 24 * 60 * 60;
constexpr int kMaxRequests = 1000000;
constexpr std::size_t kMaxCounters = 200000; // One shard, an attacker with many addresses can't fill the memory
constexpr std::size_t kMadeRoom = kMaxCounters / 8; // What a full shard lets go at once
constexpr std::chrono::hours kCounterLife(1);

namespace
{
    struct Address
    {
        int family = 0;
        std::array<unsigned char, 16> bytes{};
    };

    std::optional<Address> parse_address(std::string_view text)
    {
        std::string copy(text);
        Address address;

        if (inet_pton(AF_INET, copy.c_str(), address.bytes.data()) == 1)
        {
            address.family = AF_INET;
            return address;
        }

        if (inet_pton(AF_INET6, copy.c_str(), address.bytes.data()) != 1)
        {
            return std::nullopt;
        }

        // An IPv4 client on a dual socket looks like ::ffff:1.2.3.4
        constexpr std::array<unsigned char, 12> kMapped = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};

        if (std::equal(kMapped.begin(), kMapped.end(), address.bytes.begin()))
        {
            std::memmove(address.bytes.data(), address.bytes.data() + kMapped.size(), 4);
            address.family = AF_INET;
            return address;
        }

        address.family = AF_INET6;
        return address;
    }

    // Whom a count of one address belongs to: an IPv6 line gets a whole /64, a new address of it for every try would never be counted
    std::string counted_source(std::string_view ip)
    {
        auto address = parse_address(ip);

        if (!address)
        {
            return std::string(ip);
        }

        char text[INET6_ADDRSTRLEN] = {};

        if (address->family == AF_INET)
        {
            inet_ntop(AF_INET, address->bytes.data(), text, sizeof(text));
            return text;
        }

        std::fill(address->bytes.begin() + 8, address->bytes.end(), 0);
        inet_ntop(AF_INET6, address->bytes.data(), text, sizeof(text));

        return std::string(text) + "/64";
    }

    struct Network
    {
        Address address;
        int prefix = 0;
    };

    std::optional<Network> parse_network(std::string_view text)
    {
        std::size_t slash = text.find('/');
        auto address = parse_address(text.substr(0, slash));

        if (!address)
        {
            return std::nullopt;
        }

        int longest = address->family == AF_INET ? 32 : 128;
        int prefix = longest;

        if (slash != std::string_view::npos)
        {
            std::string_view digits = text.substr(slash + 1);
            auto result = std::from_chars(digits.data(), digits.data() + digits.size(), prefix);

            if (digits.empty() || result.ec != std::errc() || result.ptr != digits.data() + digits.size() || prefix < 0 || prefix > longest)
            {
                return std::nullopt;
            }
        }

        return Network{*address, prefix};
    }

    bool same_prefix(const Address &first, const Address &second, int prefix)
    {
        int whole = prefix / 8;
        int rest = prefix % 8;

        if (std::memcmp(first.bytes.data(), second.bytes.data(), static_cast<std::size_t>(whole)) != 0)
        {
            return false;
        }

        if (rest == 0)
        {
            return true;
        }

        int mask = 0xff << (8 - rest) & 0xff;

        return (first.bytes[static_cast<std::size_t>(whole)] & mask) == (second.bytes[static_cast<std::size_t>(whole)] & mask);
    }

    bool read_number(const json &rule, const char *name, int low, int high, int &out)
    {
        auto field = rule.find(name);

        if (field == rule.end() || !field->is_number_integer())
        {
            return false;
        }

        auto value = field->get<int64_t>();

        if (value < low || value > high)
        {
            return false;
        }

        out = static_cast<int>(value);
        return true;
    }

    bool read_networks(const json &value, const char *name, std::vector<std::string> &out)
    {
        auto field = value.find(name);

        if (field == value.end())
        {
            return true;
        }

        if (!field->is_array() || field->size() > kMaxNetworks)
        {
            return false;
        }

        for (const json &item : *field)
        {
            if (!item.is_string() || !ansekai::limits::valid_network(item.get<std::string>()))
            {
                return false;
            }

            out.push_back(item.get<std::string>());
        }

        return true;
    }

    int seconds_until(Clock::time_point now, Clock::time_point moment)
    {
        return static_cast<int>(std::ceil(std::chrono::duration<double>(moment - now).count()));
    }
} // namespace

/**
 * Read a policy
 */
std::optional<Policy> ansekai::limits::parse_policy(const json &value)
{
    if (!value.is_object())
    {
        return std::nullopt;
    }

    Policy policy;
    auto rules = value.find("rules");

    if (rules != value.end())
    {
        if (!rules->is_array() || rules->size() > kMaxRules)
        {
            return std::nullopt;
        }

        for (const json &item : *rules)
        {
            Rule rule{};
            auto scope = item.is_object() ? item.find("scope") : json::const_iterator();

            if (!item.is_object() || scope == item.end() || !scope->is_string() ||
                (*scope != "ip" && *scope != "any") ||
                !read_number(item, "windowSeconds", 1, kMaxWindow, rule.window_seconds) ||
                !read_number(item, "maxRequests", 1, kMaxRequests, rule.max_requests) ||
                !read_number(item, "blockSeconds", 0, kMaxBlock, rule.block_seconds))
            {
                return std::nullopt;
            }

            rule.scope = *scope == "ip" ? Scope::SameIp : Scope::AnyIp;
            policy.rules.push_back(rule);
        }
    }

    if (!read_networks(value, "allow", policy.allow) || !read_networks(value, "block", policy.block))
    {
        return std::nullopt;
    }

    return policy;
}

/**
 * Is the text a valid network
 */
bool ansekai::limits::valid_network(std::string_view network)
{
    return parse_network(network).has_value();
}

/**
 * Is the address inside a network
 */
bool ansekai::limits::network_contains(std::string_view network, std::string_view ip)
{
    auto parsed = parse_network(network);
    auto address = parse_address(ip);

    return parsed && address && parsed->address.family == address->family && same_prefix(parsed->address, *address, parsed->prefix);
}

/**
 * Is the address allowed to reach a module
 */
bool ansekai::limits::address_allowed(const Policy &policy, std::string_view ip)
{
    auto contains = [ip](const std::string &network) { return network_contains(network, ip); };

    if (std::ranges::any_of(policy.block, contains))
    {
        return false;
    }

    return policy.allow.empty() || std::ranges::any_of(policy.allow, contains);
}

namespace
{
    std::string counter_key(std::string_view owner, const Rule &rule, std::string_view source)
    {
        return std::format("{}|{}|{}|{}|{}", owner, rule.scope == Scope::SameIp ? source : "*", rule.window_seconds, rule.max_requests, rule.block_seconds);
    }

    // A full shard of fresh counters lets go of those seen longest ago, a block goes last: a flood of new addresses can't wipe the count of a guesser
    template <typename Counters> void make_room(Counters &counters, Clock::time_point now)
    {
        using Entry = std::pair<std::pair<bool, Clock::time_point>, typename Counters::iterator>;

        std::vector<Entry> order;

        order.reserve(counters.size());

        for (auto entry = counters.begin(); entry != counters.end(); ++entry)
        {
            order.push_back({{entry->second.blocked_until > now, entry->second.last_seen}, entry});
        }

        auto cut = order.begin() + static_cast<std::ptrdiff_t>(std::min(kMadeRoom, order.size()));

        std::nth_element(order.begin(), cut, order.end(), [](const Entry &left, const Entry &right) { return left.first < right.first; });

        for (auto entry = order.begin(); entry != cut; ++entry)
        {
            counters.erase(entry->second);
        }
    }
} // namespace

Limiter::Limiter()
{
    std::random_device device;

    for (int index = 0; index < 4; index++)
    {
        auto value = device();

        seed_.append(reinterpret_cast<const char *>(&value), sizeof(value));
    }
}

Limiter::Shard &Limiter::shard_of(const std::string &key)
{
    return shards_[std::hash<std::string>{}(seed_ + key) % shards_.size()];
}

/**
 * Count a request against one rule
 */
Verdict Limiter::check_rule(const std::string &key, const Rule &rule, Clock::time_point now)
{
    Shard &shard = shard_of(key);

    std::scoped_lock lock(shard.mutex);

    // Old counters only go when the table is full, a quiet server has nothing to clean
    if (shard.counters.size() >= kMaxCounters)
    {
        std::erase_if(shard.counters, [now](const auto &entry) { return now - entry.second.last_seen > kCounterLife; });

        if (shard.counters.size() >= kMaxCounters)
        {
            make_room(shard.counters, now);
        }
    }

    Counter &counter = shard.counters[key];
    counter.last_seen = now;

    if (counter.blocked_until > now)
    {
        return {429, "rate_limited", seconds_until(now, counter.blocked_until)};
    }

    double passed = std::chrono::duration<double>(now.time_since_epoch()).count();
    double window = rule.window_seconds;
    auto bucket = static_cast<int64_t>(std::floor(passed / window));
    double into_bucket = passed / window - std::floor(passed / window);

    if (bucket != counter.bucket)
    {
        counter.previous = bucket == counter.bucket + 1 ? counter.current : 0;
        counter.current = 0;
        counter.bucket = bucket;
    }

    // The window slides, the last bucket counts as much as it still overlaps
    double seen = counter.previous * (1.0 - into_bucket) + counter.current;

    if (seen + 1 > rule.max_requests)
    {
        if (rule.block_seconds > 0)
        {
            counter.blocked_until = now + std::chrono::seconds(rule.block_seconds);
            return {429, "rate_limited", rule.block_seconds};
        }

        return {429, "rate_limited", std::max(1, static_cast<int>(std::ceil((1.0 - into_bucket) * window)))};
    }

    counter.current += 1;

    return {};
}

/**
 * Decide about a request and count it
 */
Verdict Limiter::check(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now)
{
    if (!address_allowed(policy, ip))
    {
        return {403, "ip_blocked", 0};
    }

    Verdict worst;
    std::string source = counted_source(ip);

    for (const Rule &rule : policy.rules)
    {
        Verdict verdict = check_rule(counter_key(owner, rule, source), rule, now);

        if (verdict.status != 0 && verdict.retry_after > worst.retry_after)
        {
            worst = verdict;
        }
    }

    return worst;
}

/**
 * Take a request back
 */
void Limiter::give_back(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now)
{
    std::string source = counted_source(ip);

    for (const Rule &rule : policy.rules)
    {
        std::string key = counter_key(owner, rule, source);
        Shard &shard = shard_of(key);
        std::scoped_lock lock(shard.mutex);
        auto counter = shard.counters.find(key);
        auto bucket = static_cast<int64_t>(std::floor(std::chrono::duration<double>(now.time_since_epoch()).count() / rule.window_seconds));

        // Counted in the bucket before this one it runs out by itself
        if (counter != shard.counters.end() && counter->second.bucket == bucket && counter->second.current > 0)
        {
            counter->second.current -= 1;
        }
    }
}

/**
 * Wrong passwords of accounts
 */
Guesses::Guesses(int window_seconds, int from_one, int from_all, int few)
    : one_{.rules = {{Scope::SameIp, window_seconds, from_one, window_seconds}}, .allow = {}, .block = {}},
      all_{.rules = {{Scope::AnyIp, window_seconds, from_all, 0}}, .allow = {}, .block = {}},
      few_{.rules = {{Scope::SameIp, window_seconds, few, window_seconds}}, .allow = {}, .block = {}}
{
}

Guesses::Try Guesses::take(std::string_view account, std::string_view ip, Clock::time_point now)
{
    if (auto verdict = limiter_.check(std::format("one|{}", account), one_, ip, now); verdict.status != 0)
    {
        return {.wait = verdict.retry_after, .few = false};
    }

    if (limiter_.check(std::format("all|{}", account), all_, ip, now).status == 0)
    {
        return {};
    }

    return {.wait = limiter_.check(std::format("few|{}", account), few_, ip, now).retry_after, .few = true};
}

void Guesses::give_back(std::string_view account, std::string_view ip, const Try &taken, Clock::time_point now)
{
    limiter_.give_back(std::format("one|{}", account), one_, ip, now);

    // Only what was taken comes back: the wrong ones of strangers stay counted when the owner signs in
    taken.few ? limiter_.give_back(std::format("few|{}", account), few_, ip, now) : limiter_.give_back(std::format("all|{}", account), all_, ip, now);
}

/**
 * Whom a count of one address belongs to
 */
std::string ansekai::limits::source_of(std::string_view ip)
{
    return counted_source(ip);
}

/**
 * The line an address belongs to
 */
std::string ansekai::limits::line_of(std::string_view ip)
{
    auto address = parse_address(ip);

    if (!address || address->family == AF_INET)
    {
        return std::string(ip);
    }

    char text[INET6_ADDRSTRLEN] = {};

    std::fill(address->bytes.begin() + 6, address->bytes.end(), 0);
    inet_ntop(AF_INET6, address->bytes.data(), text, sizeof(text));

    return text;
}
