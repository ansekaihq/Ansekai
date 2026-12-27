#include "ansekai/game_mail/guard.hpp"

#include "ansekai/game_mail/forms.hpp"

#include <arpa/inet.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <stdexcept>
#include <string_view>

namespace
{
    struct Range
    {
        uint32_t first;
        int bits;
    };

    constexpr uint32_t number(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
    {
        return a << 24 | b << 16 | c << 8 | d;
    }

    // Everything IANA lists as special, with multicast, what is reserved and the address inside of Azure that answers every machine there
    constexpr std::array<Range, 20> kSpecial = {{
        {number(0, 0, 0, 0), 8},
        {number(10, 0, 0, 0), 8},
        {number(100, 64, 0, 0), 10},
        {number(127, 0, 0, 0), 8},
        {number(168, 63, 129, 16), 32},
        {number(169, 254, 0, 0), 16},
        {number(172, 16, 0, 0), 12},
        {number(192, 0, 0, 0), 24},
        {number(192, 0, 2, 0), 24},
        {number(192, 31, 196, 0), 24},
        {number(192, 52, 193, 0), 24},
        {number(192, 88, 99, 0), 24},
        {number(192, 168, 0, 0), 16},
        {number(192, 175, 48, 0), 24},
        {number(198, 18, 0, 0), 15},
        {number(198, 51, 100, 0), 24},
        {number(203, 0, 113, 0), 24},
        {number(224, 0, 0, 0), 4},
        {number(240, 0, 0, 0), 4},
        {number(255, 255, 255, 255), 32},
    }};
} // namespace

/**
 * Is this an address of the public internet
 */
bool ansekai::game_mail::public_address(uint32_t address)
{
    return std::ranges::none_of(kSpecial, [address](const Range &range) { return (address ^ range.first) >> (32 - range.bits) == 0; });
}

/**
 * Read the setting of the tests
 */
std::optional<ansekai::game_mail::TestServer> ansekai::game_mail::read_test_server(const std::string &setting)
{
    if (setting.empty())
    {
        return std::nullopt;
    }

    auto wrong = [] { return std::runtime_error("ANSEKAI_MAIL_TEST must be like mail.test,127.0.0.1:4010,/path/ca.pem, a name below .test and an address of this machine"); };
    std::size_t first = setting.find(',');
    std::size_t second = first == std::string::npos ? first : setting.find(',', first + 1);
    std::size_t colon = first == std::string::npos ? first : setting.find(':', first + 1);

    if (second == std::string::npos || colon == std::string::npos || colon > second)
    {
        throw wrong();
    }

    TestServer test{setting.substr(0, first), setting.substr(first + 1, colon - first - 1), 0, setting.substr(second + 1)};
    std::string_view port = std::string_view(setting).substr(colon + 1, second - colon - 1);
    auto read = std::from_chars(port.data(), port.data() + port.size(), test.port);
    in_addr address{};

    // An address outside of this machine would be a way past the guard for whoever can set the environment by accident
    if (!valid_host(test.host) || !test.host.ends_with(".test") || inet_pton(AF_INET, test.address.c_str(), &address) != 1 || ntohl(address.s_addr) >> 24 != 127 ||
        read.ec != std::errc() || read.ptr != port.data() + port.size() || test.port == 0 || test.authority.empty())
    {
        throw wrong();
    }

    return test;
}

/**
 * May a socket to this address open
 */
bool ansekai::game_mail::may_connect(const sockaddr_in &address, const std::string &host, const std::optional<TestServer> &test)
{
    if (address.sin_family != AF_INET)
    {
        return false;
    }

    if (test && host == test->host)
    {
        in_addr own{};

        return inet_pton(AF_INET, test->address.c_str(), &own) == 1 && address.sin_addr.s_addr == own.s_addr && ntohs(address.sin_port) == test->port;
    }

    return public_address(ntohl(address.sin_addr.s_addr));
}
