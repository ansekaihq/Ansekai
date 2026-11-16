#include "ansekai/link/kem.hpp"

#include "ansekai/link/cipher.hpp"

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>

#include <array>
#include <memory>
#include <stdexcept>

/**
 * Usings
 */
using ansekai::link::Encapsulation;

/**
 * Constants
 */
constexpr std::string_view kKeyLabel = "ansekai link key";

namespace
{
    const unsigned char *bytes(std::string_view text)
    {
        return reinterpret_cast<const unsigned char *>(text.data());
    }
} // namespace

/**
 * Make a secret for the holder of a public key
 */
std::optional<Encapsulation> ansekai::link::encapsulate(std::string_view algorithm, std::string_view public_key)
{
    std::string name(algorithm);

    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        EVP_PKEY_new_raw_public_key_ex(nullptr, name.c_str(), nullptr, bytes(public_key), public_key.size()), EVP_PKEY_free);

    if (!key)
    {
        return std::nullopt;
    }

    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(EVP_PKEY_CTX_new_from_pkey(nullptr, key.get(), nullptr), EVP_PKEY_CTX_free);

    std::size_t ciphertext_size = 0;
    std::size_t secret_size = 0;

    if (!context || EVP_PKEY_encapsulate_init(context.get(), nullptr) != 1 ||
        EVP_PKEY_encapsulate(context.get(), nullptr, &ciphertext_size, nullptr, &secret_size) != 1)
    {
        return std::nullopt;
    }

    Encapsulation result{std::string(ciphertext_size, '\0'), std::string(secret_size, '\0')};

    if (EVP_PKEY_encapsulate(context.get(), reinterpret_cast<unsigned char *>(result.ciphertext.data()), &ciphertext_size,
                             reinterpret_cast<unsigned char *>(result.secret.data()), &secret_size) != 1)
    {
        return std::nullopt;
    }

    return result;
}

/**
 * Join a secret with the key that came over TLS
 */
std::string ansekai::link::derive_key(std::string_view secret, std::string_view tls_key)
{
    std::unique_ptr<EVP_KDF, decltype(&EVP_KDF_free)> kdf(EVP_KDF_fetch(nullptr, "HKDF", nullptr), EVP_KDF_free);
    std::unique_ptr<EVP_KDF_CTX, decltype(&EVP_KDF_CTX_free)> context(EVP_KDF_CTX_new(kdf.get()), EVP_KDF_CTX_free);

    std::string digest = "SHA256";
    std::string key(kKeySize, '\0');

    std::array<OSSL_PARAM, 5> params = {
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, digest.data(), 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, const_cast<char *>(secret.data()), secret.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<char *>(tls_key.data()), tls_key.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO, const_cast<char *>(kKeyLabel.data()), kKeyLabel.size()),
        OSSL_PARAM_construct_end(),
    };

    if (!context || EVP_KDF_derive(context.get(), reinterpret_cast<unsigned char *>(key.data()), key.size(), params.data()) != 1)
    {
        throw std::runtime_error("key derivation failed");
    }

    return key;
}
