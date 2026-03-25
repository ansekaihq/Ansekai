#include "anteiku/link/cipher.hpp"

#include <openssl/evp.h>

#include <memory>
#include <stdexcept>

/**
 * Usings
 */
using anteiku::link::Cipher;

namespace
{
    using ContextPointer = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

    const EVP_CIPHER *native(Cipher cipher)
    {
        return cipher == Cipher::Aes256Gcm ? EVP_aes_256_gcm() : EVP_chacha20_poly1305();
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
Cipher anteiku::link::cipher_from(std::string_view name)
{
    return name == "aes_256_gcm" ? Cipher::Aes256Gcm : Cipher::ChaCha20Poly1305;
}

/**
 * Encrypt the text
 */
std::string anteiku::link::seal(Cipher cipher, std::string_view key, std::string_view nonce, std::string_view header, std::string_view plain)
{
    ContextPointer context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    std::string sealed(plain.size() + kTagSize, '\0');
    int size = 0;

    bool done = context != nullptr && EVP_EncryptInit_ex(context.get(), native(cipher), nullptr, bytes(key), bytes(nonce)) == 1 &&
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
std::optional<std::string> anteiku::link::open(Cipher cipher, std::string_view key, std::string_view nonce, std::string_view header, std::string_view sealed)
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

    bool done = context != nullptr && EVP_DecryptInit_ex(context.get(), native(cipher), nullptr, bytes(key), bytes(nonce)) == 1 &&
                EVP_DecryptUpdate(context.get(), nullptr, &size, bytes(header), static_cast<int>(header.size())) == 1 &&
                EVP_DecryptUpdate(context.get(), bytes(plain), &size, bytes(sealed), static_cast<int>(text_size)) == 1 &&
                EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_AEAD_SET_TAG, kTagSize, tag.data()) == 1 &&
                EVP_DecryptFinal_ex(context.get(), bytes(plain) + size, &size) == 1;

    if (!done)
    {
        return std::nullopt;
    }

    return plain;
}
