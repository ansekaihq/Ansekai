#pragma once

#include <expected>
#include <string>

// What this server asks itch.io: what a jam is, so the admin doesn't have to type it
namespace ansekai::jams::itch
{
    // Where itch.io is, the tests have one of their own
    void configure(std::string site_url);

    struct Jam
    {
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
} // namespace ansekai::jams::itch
