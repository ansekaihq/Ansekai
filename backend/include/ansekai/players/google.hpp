#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A game client signs in to Google with the SDK of its platform and hands over the ID token it got
// The token is checked here with the public keys of Google, nothing asks Google about the player
namespace ansekai::players
{
    struct GoogleAccount
    {
        std::string id; // The subject, it stays when the email changes
        std::string email;
        int64_t expires = 0; // Unix seconds, when the token runs out
        bool authority = false; // Google runs the mailbox itself, for others it only knows that somebody had it once
    };

    // Where the public keys of Google are read, tests point it at a fake one
    void set_google_keys_url(std::string url);

    // Check an ID token that Google made for one of the clients, empty means that it is wrong or old
    std::optional<GoogleAccount> verify_google_token(std::string_view token, const std::vector<std::string> &client_ids);
} // namespace ansekai::players
