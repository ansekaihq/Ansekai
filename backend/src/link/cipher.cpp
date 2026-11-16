#include "ansekai/link/cipher.hpp"

#include <openssl/evp.h>

#include <array>
#include <memory>
#include <stdexcept>

/**
 * Usings
 */
using ansekai::link::Cipher;

namespace
{
    using ContextPointer = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

    const char *name_of(Cipher cipher)
    {
        switch (cipher)
        {
        case Cipher::Aes256Gcm:
            return "AES-256-GCM";
        case Cipher::Aes128Gcm:
            return "AES-128-GCM";
        case Cipher::Aes256GcmSiv:
            return "AES-256-GCM-SIV";
        case Cipher::Aes128GcmSiv:
            return "AES-128-GCM-SIV";
        case Cipher::Aria256Gcm:
            return "ARIA-256-GCM";
        case Cipher::ChaCha20Poly1305:
            break;
        }

        return "ChaCha20-Poly1305";
    }

    // Fetching is slow, so every cipher is looked up once for the life of the process
    const EVP_CIPHER *native(Cipher cipher)
    {
        static const std::array<const EVP_CIPHER *, 6> ciphers = []
        {
            std::array<const EVP_CIPHER *, 6> found{};

            for (std::size_t index = 0; index < found.size(); index++)
            {
                found[index] = EVP_CIPHER_fetch(nullptr, name_of(static_cast<Cipher>(index)), nullptr);

                if (found[index] == nullptr)
                {
                    throw std::runtime_error("cipher is not available");
                }
            }

            return found;
        }();

        return ciphers[static_cast<std::size_t>(cipher)];
    }

    // Session keys are 32 bytes, a smaller cipher takes the first part
    std::string_view key_for(Cipher cipher, std::string_view key)
    {
        return key.substr(0, static_cast<std::size_t>(EVP_CIPHER_get_key_length(native(cipher))));
    }

    const unsigned char *bytes(std::string_view text)
    {
        return reinterpret_cast<const unsigned char *>(text.data());
    }

    unsigned char *bytes(std::string &text)
    {
        return reinterpret_cast<unsigned char *>(text.data());
    }
} // namespace

/**
 * Get the cipher of a setting
 */
Cipher ansekai::link::cipher_from(std::string_view name)
{
    if (name == "aes_256_gcm")
    {
        return Cipher::Aes256Gcm;
    }

    if (name == "aes_128_gcm")
    {
        return Cipher::Aes128Gcm;
    }

    if (name == "aes_256_gcm_siv")
    {
        return Cipher::Aes256GcmSiv;
    }

    if (name == "aes_128_gcm_siv")
    {
        return Cipher::Aes128GcmSiv;
    }

    return name == "aria_256_gcm" ? Cipher::Aria256Gcm : Cipher::ChaCha20Poly1305;
}

/**
 * Encrypt the text
 */
std::string ansekai::link::seal(Cipher cipher, std::string_view key, std::string_view nonce, std::string_view header, std::string_view plain)
{
    ContextPointer context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    std::string sealed(plain.size() + kTagSize, '\0');
    int size = 0;

    bool done = context != nullptr && EVP_EncryptInit_ex(context.get(), native(cipher), nullptr, bytes(key_for(cipher, key)), bytes(nonce)) == 1 &&
                EVP_EncryptUpdate(context.get(), nullptr, &size, bytes(header), static_cast<int>(header.size())) == 1 &&
                EVP_EncryptUpdate(context.get(), bytes(sealed), &size, bytes(plain), static_cast<int>(plain.size())) == 1 &&
                EVP_EncryptFinal_ex(context.get(), bytes(sealed) + size, &size) == 1 &&
                EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_AEAD_GET_TAG, kTagSize, bytes(sealed) + plain.size()) == 1;

    if (!done)
    {
        throw std::runtime_error("seal failed");
    }

    return sealed;
}

/**
 * Check the tag and decrypt
 */
std::optional<std::string> ansekai::link::open(Cipher cipher, std::string_view key, std::string_view nonce, std::string_view header, std::string_view sealed)
{
    if (sealed.size() < kTagSize)
    {
        return std::nullopt;
    }

    ContextPointer context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    std::size_t text_size = sealed.size() - kTagSize;
    std::string plain(text_size, '\0');
    std::string tag(sealed.substr(text_size));
    int size = 0;

    bool done = context != nullptr && EVP_DecryptInit_ex(context.get(), native(cipher), nullptr, bytes(key_for(cipher, key)), bytes(nonce)) == 1 &&
                EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_AEAD_SET_TAG, kTagSize, tag.data()) == 1 &&
                EVP_DecryptUpdate(context.get(), nullptr, &size, bytes(header), static_cast<int>(header.size())) == 1 &&
                EVP_DecryptUpdate(context.get(), bytes(plain), &size, bytes(sealed), static_cast<int>(text_size)) == 1 &&
                EVP_DecryptFinal_ex(context.get(), bytes(plain) + size, &size) == 1;

    if (!done)
    {
        return std::nullopt;
    }

    return plain;
}
