#include "ansekai/auth/crypto.hpp"

#include "ansekai/http/response.hpp"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <semaphore>
#include <cstdint>
#include <format>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

/**
 * Constants
 */
constexpr uint32_t kMemoryKib = 64 * 1024;
constexpr uint32_t kIterations = 3;
constexpr uint32_t kLanes = 1;
constexpr std::size_t kSaltSize = 16;
constexpr std::size_t kHashSize = 32;
constexpr std::chrono::seconds kHashWait(1); // A hash that finds no room this long answers busy, it doesn't hold a worker longer

namespace
{
    using KeyPointer = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    using DigestPointer = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

    constexpr std::size_t kEdKeySize = 32;
    constexpr std::size_t kEdSignatureSize = 64;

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

    std::optional<std::string> from_hex(std::string_view text)
    {
        if (text.size() % 2 != 0)
        {
            return std::nullopt;
        }

        std::string data(text.size() / 2, '\0');

        for (std::size_t index = 0; index < data.size(); index++)
        {
            unsigned value = 0;
            auto [end, error] = std::from_chars(text.data() + index * 2, text.data() + index * 2 + 2, value, 16);

            if (error != std::errc{} || end != text.data() + index * 2 + 2)
            {
                return std::nullopt;
            }

            data[index] = static_cast<char>(value);
        }

        return data;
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

    // Hashes at once: each takes its memory and a core, a flood of sign ins leaves the rest of the server its workers and memory
    std::ptrdiff_t hash_slots()
    {
        return std::clamp<std::ptrdiff_t>(std::thread::hardware_concurrency() / 2, 1, 4);
    }

    // The hashes of players, shared by the games: a game takes every slot while no other game waits, but while one waits
    // a game holds at most half of them, so a flood of sign ins through the public key of one game doesn't stop the players of the others
    class PlayerSlots
    {
    public:
        explicit PlayerSlots(int slots) : slots_(slots), share_(std::max(1, slots / 2)) {}

        bool take(const std::string &game)
        {
            std::unique_lock lock(mutex_);
            auto deadline = std::chrono::steady_clock::now() + kHashWait;

            waiting_[game]++;

            bool taken = changed_.wait_until(lock, deadline, [&] { return used_ < slots_ && (held(game) < share_ || !others_wait(game)); });

            if (--waiting_[game] == 0)
            {
                waiting_.erase(game);
            }

            if (taken)
            {
                used_++;
                held_[game]++;
            }

            // Another game may take a slot now that this one stopped waiting
            changed_.notify_all();

            return taken;
        }

        void give(const std::string &game)
        {
            {
                std::scoped_lock lock(mutex_);

                used_--;

                if (--held_[game] == 0)
                {
                    held_.erase(game);
                }
            }

            changed_.notify_all();
        }

    private:
        int held(const std::string &game) const
        {
            auto found = held_.find(game);

            return found == held_.end() ? 0 : found->second;
        }

        bool others_wait(const std::string &game) const
        {
            return std::ranges::any_of(waiting_, [&](const auto &entry) { return entry.first != game && entry.second > 0; });
        }

        std::mutex mutex_;
        std::condition_variable changed_;
        std::map<std::string, int> held_;
        std::map<std::string, int> waiting_;
        int used_ = 0;
        int slots_;
        int share_;
    };

    // A slot for one hash, given back when it ends: the panel and the admin have their own, players share theirs by game
    class HashSlot
    {
    public:
        explicit HashSlot(std::string_view game) : game_(game)
        {
            bool taken = game_.empty() ? panel().try_acquire_for(kHashWait) : players().take(game_);

            if (!taken)
            {
                throw ansekai::http::Busy("no room for a password hash");
            }
        }

        HashSlot(const HashSlot &) = delete;
        HashSlot &operator=(const HashSlot &) = delete;

        ~HashSlot()
        {
            if (game_.empty())
            {
                panel().release();
            }
            else
            {
                players().give(game_);
            }
        }

    private:
        static std::counting_semaphore<> &panel()
        {
            static std::counting_semaphore<> slots(std::max<std::ptrdiff_t>(1, hash_slots() / 2));
            return slots;
        }

        static PlayerSlots &players()
        {
            static PlayerSlots slots(static_cast<int>(hash_slots()));
            return slots;
        }

        std::string game_;
    };

    std::vector<unsigned char> argon2(std::string_view password, const std::vector<unsigned char> &salt, uint32_t memory,
                                      uint32_t iterations, uint32_t lanes, std::size_t size, std::string_view game)
    {
        HashSlot slot(game);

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
std::string ansekai::auth::random_token(std::size_t bytes)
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
std::string ansekai::auth::sha256_hex(std::string_view text)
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
 * Lock a text with AES-256-GCM
 */
std::string ansekai::auth::encrypt_text(std::string_view key, std::string_view text)
{
    std::vector<unsigned char> key_bytes;

    if (!from_hex(key, key_bytes) || key_bytes.size() != 32)
    {
        throw std::runtime_error("the secret key isn't 32 bytes of hex");
    }

    std::vector<unsigned char> out(12 + text.size() + 16);
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int size = 0;
    int total = 0;

    if (RAND_bytes(out.data(), 12) != 1 || !context || EVP_EncryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, key_bytes.data(), out.data()) != 1 ||
        EVP_EncryptUpdate(context.get(), out.data() + 12, &size, reinterpret_cast<const unsigned char *>(text.data()), static_cast<int>(text.size())) != 1)
    {
        throw std::runtime_error("encrypting failed");
    }

    total = size;

    if (EVP_EncryptFinal_ex(context.get(), out.data() + 12 + total, &size) != 1 || EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_GET_TAG, 16, out.data() + 12 + text.size()) != 1)
    {
        throw std::runtime_error("encrypting failed");
    }

    return to_hex(out.data(), out.size());
}

/**
 * Open what encrypt_text locked
 */
std::optional<std::string> ansekai::auth::decrypt_text(std::string_view key, std::string_view locked)
{
    std::vector<unsigned char> key_bytes;
    std::vector<unsigned char> in;

    if (!from_hex(key, key_bytes) || key_bytes.size() != 32 || !from_hex(locked, in) || in.size() < 12 + 16)
    {
        return std::nullopt;
    }

    std::size_t length = in.size() - 12 - 16;
    std::string text(length, '\0');
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int size = 0;

    if (!context || EVP_DecryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, key_bytes.data(), in.data()) != 1 ||
        EVP_DecryptUpdate(context.get(), reinterpret_cast<unsigned char *>(text.data()), &size, in.data() + 12, static_cast<int>(length)) != 1 ||
        EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_TAG, 16, in.data() + 12 + length) != 1 ||
        EVP_DecryptFinal_ex(context.get(), reinterpret_cast<unsigned char *>(text.data()) + size, &size) != 1)
    {
        return std::nullopt;
    }

    return text;
}

/**
 * Sign a text with a key
 */
std::string ansekai::auth::hmac_sha256_hex(std::string_view key, std::string_view text)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    std::size_t size = 0;

    if (EVP_Q_mac(nullptr, "HMAC", nullptr, "SHA256", nullptr, key.data(), key.size(), reinterpret_cast<const unsigned char *>(text.data()), text.size(), digest, sizeof(digest), &size) ==
        nullptr)
    {
        throw std::runtime_error("hmac failed");
    }

    return to_hex(digest, static_cast<unsigned int>(size));
}

/**
 * Compare without telling where
 */
bool ansekai::auth::same_text(std::string_view first, std::string_view second)
{
    return first.size() == second.size() && CRYPTO_memcmp(first.data(), second.data(), first.size()) == 0;
}

/**
 * Hash a password
 */
std::string ansekai::auth::hash_password(std::string_view password, std::string_view game)
{
    std::vector<unsigned char> salt(kSaltSize);

    if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1)
    {
        throw std::runtime_error("no random bytes");
    }

    auto hash = argon2(password, salt, kMemoryKib, kIterations, kLanes, kHashSize, game);

    // The settings stay with the hash, so they can get stronger without breaking old passwords
    return std::format("argon2id${}${}${}${}${}", kMemoryKib, kIterations, kLanes, to_hex(salt.data(), salt.size()),
                       to_hex(hash.data(), hash.size()));
}

/**
 * Check a password against a hash
 */
bool ansekai::auth::verify_password(std::string_view password, const std::string &hash, std::string_view game)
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

    auto actual = argon2(password, salt, std::stoul(memory), std::stoul(iterations), std::stoul(lanes), expected.size(), game);

    return CRYPTO_memcmp(actual.data(), expected.data(), expected.size()) == 0;
}

/**
 * Spend the time of a password check
 */
void ansekai::auth::waste_password_check(std::string_view password, std::string_view game)
{
    static const std::string hash = hash_password("placeholder");

    verify_password(password, hash, game);
}

/**
 * Make a new Ed25519 pair
 */
ansekai::auth::SigningKeys ansekai::auth::signing_keys()
{
    KeyPointer pair(EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"), EVP_PKEY_free);
    unsigned char private_key[kEdKeySize];
    unsigned char public_key[kEdKeySize];
    std::size_t private_size = kEdKeySize;
    std::size_t public_size = kEdKeySize;

    if (!pair || EVP_PKEY_get_raw_private_key(pair.get(), private_key, &private_size) != 1 ||
        EVP_PKEY_get_raw_public_key(pair.get(), public_key, &public_size) != 1)
    {
        throw std::runtime_error("signing key failed");
    }

    return {to_hex(private_key, private_size), to_hex(public_key, public_size)};
}

/**
 * Sign the data
 */
std::string ansekai::auth::sign(std::string_view private_key, std::string_view data)
{
    auto raw = from_hex(private_key);
    KeyPointer key(raw ? EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, reinterpret_cast<const unsigned char *>(raw->data()), raw->size()) : nullptr,
                   EVP_PKEY_free);
    DigestPointer context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    unsigned char signature[kEdSignatureSize];
    std::size_t size = kEdSignatureSize;

    if (!key || !context || EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr, key.get()) != 1 ||
        EVP_DigestSign(context.get(), signature, &size, reinterpret_cast<const unsigned char *>(data.data()), data.size()) != 1)
    {
        throw std::runtime_error("signing failed");
    }

    return to_hex(signature, size);
}

/**
 * Check a signature
 */
bool ansekai::auth::verify_signature(std::string_view public_key, std::string_view data, std::string_view signature)
{
    auto raw = from_hex(public_key);
    auto bytes = from_hex(signature);

    if (!raw || !bytes || raw->size() != kEdKeySize || bytes->size() != kEdSignatureSize)
    {
        return false;
    }

    KeyPointer key(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, reinterpret_cast<const unsigned char *>(raw->data()), raw->size()), EVP_PKEY_free);
    DigestPointer context(EVP_MD_CTX_new(), EVP_MD_CTX_free);

    return key && context && EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, key.get()) == 1 &&
           EVP_DigestVerify(context.get(), reinterpret_cast<const unsigned char *>(bytes->data()), bytes->size(),
                            reinterpret_cast<const unsigned char *>(data.data()), data.size()) == 1;
}

/**
 * Make an X25519 pair
 */
ansekai::auth::SigningKeys ansekai::auth::exchange_keys()
{
    KeyPointer pair(EVP_PKEY_Q_keygen(nullptr, nullptr, "X25519"), EVP_PKEY_free);
    unsigned char private_key[kEdKeySize];
    unsigned char public_key[kEdKeySize];
    std::size_t private_size = kEdKeySize;
    std::size_t public_size = kEdKeySize;

    if (!pair || EVP_PKEY_get_raw_private_key(pair.get(), private_key, &private_size) != 1 ||
        EVP_PKEY_get_raw_public_key(pair.get(), public_key, &public_size) != 1)
    {
        throw std::runtime_error("exchange key failed");
    }

    return {to_hex(private_key, private_size), to_hex(public_key, public_size)};
}

/**
 * The secret of an exchange
 */
std::string ansekai::auth::exchange_secret(std::string_view private_key, std::string_view public_key)
{
    auto own = from_hex(private_key);
    auto other = from_hex(public_key);

    if (!own || !other || own->size() != kEdKeySize || other->size() != kEdKeySize)
    {
        return "";
    }

    KeyPointer mine(EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, reinterpret_cast<const unsigned char *>(own->data()), own->size()), EVP_PKEY_free);
    KeyPointer theirs(EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, reinterpret_cast<const unsigned char *>(other->data()), other->size()), EVP_PKEY_free);
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(mine ? EVP_PKEY_CTX_new(mine.get(), nullptr) : nullptr, EVP_PKEY_CTX_free);
    unsigned char secret[kEdKeySize];
    std::size_t size = sizeof(secret);

    // A key of all zeros or of a small group gives a secret of zeros, OpenSSL refuses it here
    if (!theirs || !context || EVP_PKEY_derive_init(context.get()) != 1 || EVP_PKEY_derive_set_peer(context.get(), theirs.get()) != 1 ||
        EVP_PKEY_derive(context.get(), secret, &size) != 1)
    {
        return "";
    }

    return to_hex(secret, size);
}
