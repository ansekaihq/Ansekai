#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace ansekai::link
{
    struct Encapsulation
    {
        std::string ciphertext; // Goes to the client, only its private key opens this
        std::string secret;
    };

    // Make a secret for the holder of a public key, empty means that the key is not valid for the algorithm
    std::optional<Encapsulation> encapsulate(std::string_view algorithm, std::string_view public_key);

    // Join a secret with the key that came over TLS, breaking one of them later doesn't open the session
    std::string derive_key(std::string_view secret, std::string_view tls_key);
} // namespace ansekai::link
