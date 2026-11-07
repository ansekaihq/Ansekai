#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace anteiku::auth
{
    // Get random bytes as hex text, they are safe to use as secrets
    std::string random_token(std::size_t bytes);

    // Get the SHA-256 of the text as hex text
    std::string sha256_hex(std::string_view text);

    // Hash a password with Argon2id, it takes a noticeable time on purpose
    std::string hash_password(std::string_view password);

    // Check a password against a hash from hash_password
    bool verify_password(std::string_view password, const std::string &hash);
} // namespace anteiku::auth
