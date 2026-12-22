#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace ansekai::auth
{
    // Get random bytes as hex text, they are safe to use as secrets
    std::string random_token(std::size_t bytes);

    // Get the SHA-256 of the text as hex text
    std::string sha256_hex(std::string_view text);

    // Get the HMAC-SHA256 of the text with the key as hex text, members of a network sign their calls with it
    std::string hmac_sha256_hex(std::string_view key, std::string_view text);

    // Compare two texts in a time that doesn't tell where they differ
    bool same_text(std::string_view first, std::string_view second);

    // Hash a password with Argon2id, it takes a noticeable time on purpose.
    // The game of a player names whose slots it takes: players share theirs fairly by game, the panel and the admin have their own, an empty game.
    // A hash that finds no slot in a second throws http::Busy
    std::string hash_password(std::string_view password, std::string_view game = {});

    // Check a password against a hash from hash_password
    bool verify_password(std::string_view password, const std::string &hash, std::string_view game = {});

    // Costs as much as a real check, so the time of a login doesn't tell if an email has an account
    void waste_password_check(std::string_view password, std::string_view game = {});

    // Lock a text with AES-256-GCM under a key of 64 hex letters, the answer is hex text with a fresh nonce in front. A key that isn't one throws
    std::string encrypt_text(std::string_view key, std::string_view text);

    // Open what encrypt_text locked, nothing comes back when the key is wrong or the text was changed
    std::optional<std::string> decrypt_text(std::string_view key, std::string_view locked);

    // An Ed25519 pair as hex text, whoever has the public half can check what the private half signed
    struct SigningKeys
    {
        std::string private_key;
        std::string public_key;
    };

    // Make a new pair
    SigningKeys signing_keys();

    // Sign the data, the signature is hex text
    std::string sign(std::string_view private_key, std::string_view data);

    // Check a signature from sign, a key or a signature that isn't hex fails the check
    bool verify_signature(std::string_view public_key, std::string_view data, std::string_view signature);

    // An X25519 pair as hex text for one exchange, like one connection between members, it is dropped after it
    SigningKeys exchange_keys();

    // The secret both sides of an exchange get as hex text, empty when the public key of the other side isn't one
    std::string exchange_secret(std::string_view private_key, std::string_view public_key);
} // namespace ansekai::auth
