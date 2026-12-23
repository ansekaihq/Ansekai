#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace ansekai::limits
{
    using Clock = std::chrono::steady_clock;

    enum class Scope
    {
        SameIp, // Every address has its own count
        AnyIp   // All addresses share one count
    };

    // More than max_requests in window_seconds blocks for block_seconds, zero only refuses until the count drops
    struct Rule
    {
        Scope scope;
        int window_seconds;
        int max_requests;
        int block_seconds;
    };

    // What a module allows, an empty allow list means every address
    struct Policy
    {
        std::vector<Rule> rules;
        std::vector<std::string> allow;
        std::vector<std::string> block;
    };

    struct Verdict
    {
        int status = 0; // Zero means that the request can go on
        const char *code = "";
        int retry_after = 0; // Seconds
    };

    // Read a policy and check every value, empty means that something is out of range
    std::optional<Policy> parse_policy(const nlohmann::json &value);

    // Is the address inside a network like 10.0.0.0/8, 2001:db8::/32 or a single address
    bool network_contains(std::string_view network, std::string_view ip);

    // Is the text a valid network
    bool valid_network(std::string_view network);

    // Is the address allowed to reach a module
    bool address_allowed(const Policy &policy, std::string_view ip);

    // Counts requests of all games, it is safe for all threads
    class Limiter
    {
    public:
        Limiter();

        // Decide about a request and count it, owner tells which module of which game this is
        Verdict check(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now = Clock::now());

        // Take a request back that check counted, one that turned out not to count
        void give_back(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now = Clock::now());

    private:
        struct Counter
        {
            int64_t bucket = 0;
            double current = 0;
            double previous = 0;
            Clock::time_point blocked_until = {};
            Clock::time_point last_seen = {};
        };

        struct Shard
        {
            std::mutex mutex;
            std::unordered_map<std::string, Counter> counters;
        };

        Verdict check_rule(const std::string &key, const Rule &rule, Clock::time_point now);

        Shard &shard_of(const std::string &key);

        std::string seed_; // Random for each limiter, nobody picks keys that all land in one shard
        std::array<Shard, 16> shards_;
    };

    // Wrong passwords of accounts. A try is taken before the password is checked, so tries sent at once each count, and a right one is given back.
    // One address waits after its own wrong tries. Once an account got many from everywhere, every address has only a few: guessing from many
    // addresses gets slow, and the owner still has the tries of its own address, nobody can lock it out
    class Guesses
    {
    public:
        Guesses(int window_seconds, int from_one, int from_all, int few);

        struct Try
        {
            int wait = 0;     // Seconds this address waits before its next try, 0 when it may try now
            bool few = false; // It came out of the few an address has once the account got many wrong ones
        };

        Try take(std::string_view account, std::string_view ip, Clock::time_point now = Clock::now());

        // The password was right
        void give_back(std::string_view account, std::string_view ip, const Try &taken, Clock::time_point now = Clock::now());

    private:
        Limiter limiter_;
        Policy one_;
        Policy all_;
        Policy few_;
    };

    // Whom a count of one address belongs to: an IPv6 line has a whole /64
    std::string source_of(std::string_view ip);

    // The line an address belongs to, wider than what one count covers: a provider gives an IPv6 customer up to a /48, 65536 networks that each count alone
    std::string line_of(std::string_view ip);
} // namespace ansekai::limits
