#include "anteiku/auth/crypto.hpp"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>

#include <charconv>
#include <cstdint>
#include <format>
#include <sstream>
#include <stdexcept>
#include <vector>

/**
 * Constants
 */
constexpr uint32_t kMemoryKib = 64 * 1024;
constexpr uint32_t kIterations = 3;
constexpr uint32_t kLanes = 1;
constexpr std::size_t kSaltSize = 16;
constexpr std::size_t kHashSize = 32;

namespace
{
    std::string to_hex(const unsigned char *data, std::size_t size)
    {
        static constexpr char kDigits[] = "0123456789abcdef";

        std::string text;
        text.reserve(size * 2);

        for (std::size_t index = 0; index < size; index++)
        {
            text.push_back(kDigits[data[index] >> 4]);
            text.push_back(kDigits[data[index] & 0xf]);
        }

        return text;
    }

    bool from_hex(std::string_view text, std::vector<unsigned char> &bytes)
    {
        if (text.size() % 2 != 0)
        {
            return false;
        }

        bytes.resize(text.size() / 2);

        for (std::size_t index = 0; index < bytes.size(); index++)
        {
            auto [end, error] = std::from_chars(text.data() + index * 2, text.data() + index * 2 + 2, bytes[index], 16);

            if (error != std::errc() || end != text.data() + index * 2 + 2)
            {
                return false;
            }
        }

        return true;
    }

    std::vector<unsigned char> argon2(std::string_view password, const std::vector<unsigned char> &salt, uint32_t memory,
                                      uint32_t iterations, uint32_t lanes, std::size_t size)
    {
        std::vector<unsigned char> output(size);
        uint32_t threads = 1;

        EVP_KDF *kdf = EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr);
        EVP_KDF_CTX *context = kdf != nullptr ? EVP_KDF_CTX_new(kdf) : nullptr;

        OSSL_PARAM parameters[] = {
            OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char *>(password.data()), password.size()),
            OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<unsigned char *>(salt.data()), salt.size()),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &iterations),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_THREADS, &threads),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
            OSSL_PARAM_construct_end(),
        };

        int result = context != nullptr ? EVP_KDF_derive(context, output.data(), output.size(), parameters) : 0;

        EVP_KDF_CTX_free(context);
        EVP_KDF_free(kdf);

        if (result != 1)
        {
            throw std::runtime_error("argon2 failed");
        }

        return output;
    }
} // namespace

/**
 * Get random bytes as hex text
 */
std::string anteiku::auth::random_token(std::size_t bytes)
{
    std::vector<unsigned char> data(bytes);

    if (RAND_bytes(data.data(), static_cast<int>(data.size())) != 1)
    {
        throw std::runtime_error("no random bytes");
    }

    return to_hex(data.data(), data.size());
}

/**
 * Get the SHA-256 of the text
 */
std::string anteiku::auth::sha256_hex(std::string_view text)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int size = 0;

    if (EVP_Digest(text.data(), text.size(), digest, &size, EVP_sha256(), nullptr) != 1)
    {
        throw std::runtime_error("sha256 failed");
    }

    return to_hex(digest, size);
}

/**
 * Hash a password
 */
std::string anteiku::auth::hash_password(std::string_view password)
{
    std::vector<unsigned char> salt(kSaltSize);

    if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1)
    {
        throw std::runtime_error("no random bytes");
    }

    auto hash = argon2(password, salt, kMemoryKib, kIterations, kLanes, kHashSize);

    // The settings stay with the hash, so they can get stronger without breaking old passwords
    return std::format("argon2id${}${}${}${}${}", kMemoryKib, kIterations, kLanes, to_hex(salt.data(), salt.size()),
                       to_hex(hash.data(), hash.size()));
}

/**
 * Check a password against a hash
 */
bool anteiku::auth::verify_password(std::string_view password, const std::string &hash)
{
    std::istringstream stream(hash);
    std::string name, memory, iterations, lanes, salt_text, hash_text;

    if (!std::getline(stream, name, '$') || name != "argon2id" || !std::getline(stream, memory, '$') ||
        !std::getline(stream, iterations, '$') || !std::getline(stream, lanes, '$') ||
        !std::getline(stream, salt_text, '$') || !std::getline(stream, hash_text, '$'))
    {
        return false;
    }

    std::vector<unsigned char> salt;
    std::vector<unsigned char> expected;

    if (!from_hex(salt_text, salt) || !from_hex(hash_text, expected))
    {
        return false;
    }

    auto actual = argon2(password, salt, std::stoul(memory), std::stoul(iterations), std::stoul(lanes), expected.size());

    return CRYPTO_memcmp(actual.data(), expected.data(), expected.size()) == 0;
}

/**
 * Spend the time of a password check
 */
void anteiku::auth::waste_password_check(std::string_view password)
{
    static const std::string hash = hash_password("placeholder");

    verify_password(password, hash);
}
