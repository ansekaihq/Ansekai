#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

// What this server asks itch.io: who somebody is, what a jam is and which accounts sent a game to it
namespace ansekai::jams::itch
{
    // Where itch.io is, the tests have one of their own
    void configure(std::string site_url, std::string api_url);

    struct Account
    {
        int64_t id;
        std::string username;
        std::string url; // Its page, like https://name.itch.io
    };

    struct Jam
    {
        int64_t id;
        std::string name;
        std::string slug;
        std::string ends_at; // The end of the voting, or of the jam when nobody votes. ISO 8601 in UTC
    };

    enum class Problem
    {
        Unreachable,
        Blocked, // It answers, but keeps this server off its pages, as it does with many addresses of data centers
        NotAJam
    };

    // The part of an address of a jam after itch.io/jam/, empty for any other address
    std::string slug_of(const std::string &page);

    // Read the page of a jam
    std::expected<Jam, Problem> look(const std::string &slug);

    // Did this account send a game to a jam, alone or with others. Empty when itch.io doesn't say
    // Its list is kept for two minutes, many people ask at once
    std::optional<bool> sent_a_game(int64_t jam_id, const Account &account);

    // The page of itch.io that asks its visitor whether this server may know who it is
    std::string sign_in_url(const std::string &client_id, const std::string &callback, const std::string &state, const std::string &verifier);

    // Trade the code of the callback for the account. The token it needs for that isn't kept
    std::optional<Account> account_of(const std::string &client_id, const std::string &callback, const std::string &code, const std::string &verifier);
} // namespace ansekai::jams::itch
