#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ansekai::link
{
    enum class Cipher
    {
        ChaCha20Poly1305,
        Aes256Gcm,
        Aes128Gcm,
        Aes256GcmSiv, // A repeated nonce doesn't break them, so they cost more
        Aes128GcmSiv,
        Aria256Gcm
    };

    inline constexpr std::size_t kKeySize = 32;
    inline constexpr std::size_t kNonceSize = 12;
    inline constexpr std::size_t kTagSize = 16;

    // Get the cipher of a setting, unknown text gives the default one
    Cipher cipher_from(std::string_view name);

    // Encrypt the text and add a tag to the end, nonce must never repeat with the same key
    std::string seal(Cipher cipher, std::string_view key, std::string_view nonce, std::string_view header, std::string_view plain);

    // Check the tag and decrypt, empty means that the bytes or the header were changed
    std::optional<std::string> open(Cipher cipher, std::string_view key, std::string_view nonce, std::string_view header, std::string_view sealed);
} // namespace ansekai::link
