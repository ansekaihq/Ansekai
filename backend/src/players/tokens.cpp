#include "ansekai/players/tokens.hpp"

#include "ansekai/core/json.hpp"

#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

/**
 * Usings
 */
using ansekai::players::TokenCheck;
using ansekai::players::TokenClaims;
using ansekai::players::TokenKeys;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kSecretSize = 32;
constexpr std::size_t kEdKeySize = 32;
constexpr std::size_t kEdSignatureSize = 64;
constexpr const char *kIssuer = "ansekai";
constexpr std::string_view kPasetoHeader = "v4.public.";
constexpr std::array<std::string_view, 4> kTypes = {"opaque", "jwt_hs256", "jwt_eddsa", "paseto_v4_public"};

// Headers are compared as whole text, so a token can't pick its own algorithm
constexpr std::string_view kHs256Header = R"({"alg":"HS256","typ":"JWT"})";
constexpr std::string_view kEdDsaHeader = R"({"alg":"EdDSA","typ":"JWT"})";

namespace
{
    using KeyPointer = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    using DigestPointer = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

    const unsigned char *bytes(std::string_view text)
    {
        return reinterpret_cast<const unsigned char *>(text.data());
    }

    std::string encode(std::string_view data)
    {
        std::string text((data.size() + 2) / 3 * 4 + 1, '\0');
        int size = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(text.data()), bytes(data), static_cast<int>(data.size()));

        text.resize(static_cast<std::size_t>(size));
        std::ranges::replace(text, '+', '-');
        std::ranges::replace(text, '/', '_');

        while (!text.empty() && text.back() == '=')
        {
            text.pop_back();
        }

        return text;
    }

    std::optional<std::string> decode(std::string_view text)
    {
        if (text.size() % 4 == 1 || text.find_first_of("+/=") != std::string_view::npos)
        {
            return std::nullopt;
        }

        std::string padded(text);
        std::ranges::replace(padded, '-', '+');
        std::ranges::replace(padded, '_', '/');

        std::size_t padding = (4 - padded.size() % 4) % 4;
        padded.append(padding, '=');

        std::string data(padded.size() / 4 * 3 + 1, '\0');
        int size = EVP_DecodeBlock(reinterpret_cast<unsigned char *>(data.data()), bytes(padded), static_cast<int>(padded.size()));

        if (size < 0)
        {
            return std::nullopt;
        }

        data.resize(static_cast<std::size_t>(size) - padding);

        return data;
    }

    std::string hmac(std::string_view key, std::string_view data)
    {
        std::string out(EVP_MAX_MD_SIZE, '\0');
        unsigned size = 0;

        HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), bytes(data), data.size(), reinterpret_cast<unsigned char *>(out.data()), &size);
        out.resize(size);

        return out;
    }

    std::string ed_sign(std::string_view private_key, std::string_view data)
    {
        KeyPointer key(EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, bytes(private_key), private_key.size()), EVP_PKEY_free);
        DigestPointer context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        std::string signature(kEdSignatureSize, '\0');
        std::size_t size = signature.size();

        if (!key || !context || EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr, key.get()) != 1 ||
            EVP_DigestSign(context.get(), reinterpret_cast<unsigned char *>(signature.data()), &size, bytes(data), data.size()) != 1)
        {
            throw std::runtime_error("token signing failed");
        }

        return signature;
    }

    bool ed_verify(std::string_view public_key, std::string_view data, std::string_view signature)
    {
        KeyPointer key(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, bytes(public_key), public_key.size()), EVP_PKEY_free);
        DigestPointer context(EVP_MD_CTX_new(), EVP_MD_CTX_free);

        return key && context && EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, key.get()) == 1 &&
               EVP_DigestVerify(context.get(), bytes(signature), signature.size(), bytes(data), data.size()) == 1;
    }

    void put_length(std::string &out, uint64_t value)
    {
        for (int index = 0; index < 8; index++)
        {
            out.push_back(static_cast<char>(value >> (index * 8) & 0xff));
        }
    }

    // The way PASETO joins its parts, nothing can move from one part to another
    std::string pre_auth(std::initializer_list<std::string_view> parts)
    {
        std::string out;
        put_length(out, parts.size());

        for (std::string_view part : parts)
        {
            put_length(out, part.size());
            out += part;
        }

        return out;
    }

    std::string iso_time(int64_t seconds)
    {
        std::time_t time = static_cast<std::time_t>(seconds);
        std::tm parts{};

        gmtime_r(&time, &parts);

        return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}+00:00", parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec);
    }

    std::optional<int64_t> read_iso_time(const std::string &text)
    {
        std::tm parts{};

        if (std::sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d+00:00", &parts.tm_year, &parts.tm_mon, &parts.tm_mday, &parts.tm_hour, &parts.tm_min, &parts.tm_sec) != 6)
        {
            return std::nullopt;
        }

        parts.tm_year -= 1900;
        parts.tm_mon -= 1;

        return timegm(&parts);
    }

    // A token without exp never ends, the signature already proved that the game made it so
    TokenCheck read_claims(const json &claims, std::string_view game_id, int64_t now, std::optional<int64_t> expires)
    {
        if (!claims.is_object() || claims.value("iss", "") != kIssuer || claims.value("aud", "") != game_id || (claims.contains("exp") && !expires))
        {
            return TokenCheck::Invalid;
        }

        return expires && *expires <= now ? TokenCheck::Expired : TokenCheck::Valid;
    }

    TokenCheck check_jwt(std::string_view token, const TokenKeys &keys, std::string_view game_id, int64_t now)
    {
        std::size_t first = token.find('.');
        std::size_t second = token.find('.', first + 1);

        if (first == std::string_view::npos || second == std::string_view::npos || token.find('.', second + 1) != std::string_view::npos)
        {
            return TokenCheck::Invalid;
        }

        std::string_view header = token.substr(0, first);
        std::string_view signed_part = token.substr(0, second);
        auto payload = decode(token.substr(first + 1, second - first - 1));
        auto signature = decode(token.substr(second + 1));

        if (!payload || !signature)
        {
            return TokenCheck::Invalid;
        }

        bool valid = false;

        if (header == encode(kHs256Header))
        {
            std::string expected = hmac(keys.secret, signed_part);

            valid = expected.size() == signature->size() && CRYPTO_memcmp(expected.data(), signature->data(), expected.size()) == 0;
        }
        else if (header == encode(kEdDsaHeader))
        {
            valid = ed_verify(keys.public_key, signed_part, *signature);
        }

        if (!valid)
        {
            return TokenCheck::Invalid;
        }

        json claims = ansekai::core::parse_json(*payload);
        auto expires = claims.is_object() && claims.contains("exp") && claims["exp"].is_number_integer() ? std::optional(claims["exp"].get<int64_t>()) : std::nullopt;

        return read_claims(claims, game_id, now, expires);
    }

    TokenCheck check_paseto(std::string_view token, const TokenKeys &keys, std::string_view game_id, int64_t now)
    {
        auto data = decode(token.substr(kPasetoHeader.size()));

        if (!data || data->size() <= kEdSignatureSize)
        {
            return TokenCheck::Invalid;
        }

        std::string_view message = std::string_view(*data).substr(0, data->size() - kEdSignatureSize);
        std::string_view signature = std::string_view(*data).substr(message.size());

        if (!ed_verify(keys.public_key, pre_auth({kPasetoHeader, message, "", ""}), signature))
        {
            return TokenCheck::Invalid;
        }

        json claims = ansekai::core::parse_json(message);
        auto expires = claims.is_object() && claims.contains("exp") && claims["exp"].is_string() ? read_iso_time(claims["exp"].get<std::string>()) : std::nullopt;

        return read_claims(claims, game_id, now, expires);
    }
} // namespace

/**
 * Make the keys of a game
 */
TokenKeys ansekai::players::make_token_keys()
{
    TokenKeys keys;

    keys.secret.resize(kSecretSize);

    if (RAND_bytes(reinterpret_cast<unsigned char *>(keys.secret.data()), static_cast<int>(kSecretSize)) != 1)
    {
        throw std::runtime_error("random failed");
    }

    EVP_PKEY *raw = EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519");
    KeyPointer pair(raw, EVP_PKEY_free);

    keys.private_key.resize(kEdKeySize);
    keys.public_key.resize(kEdKeySize);

    std::size_t private_size = kEdKeySize;
    std::size_t public_size = kEdKeySize;

    if (!pair ||
        EVP_PKEY_get_raw_private_key(pair.get(), reinterpret_cast<unsigned char *>(keys.private_key.data()), &private_size) != 1 ||
        EVP_PKEY_get_raw_public_key(pair.get(), reinterpret_cast<unsigned char *>(keys.public_key.data()), &public_size) != 1)
    {
        throw std::runtime_error("token key failed");
    }

    return keys;
}

/**
 * Is the text a token type
 */
bool ansekai::players::known_token_type(std::string_view type)
{
    return std::ranges::contains(kTypes, type);
}

/**
 * Make a signed token
 */
std::string ansekai::players::issue_token(std::string_view type, const TokenKeys &keys, const TokenClaims &claims)
{
    json payload = {{"iss", kIssuer}, {"sub", claims.player_id}, {"aud", claims.game_id}, {"jti", claims.session_id}};

    if (type == "paseto_v4_public")
    {
        payload["iat"] = iso_time(claims.issued_at);

        if (claims.expires_at != 0)
        {
            payload["exp"] = iso_time(claims.expires_at);
        }

        std::string message = payload.dump();

        return std::string(kPasetoHeader) + encode(message + ed_sign(keys.private_key, pre_auth({kPasetoHeader, message, "", ""})));
    }

    payload["iat"] = claims.issued_at;

    if (claims.expires_at != 0)
    {
        payload["exp"] = claims.expires_at;
    }

    bool symmetric = type == "jwt_hs256";
    std::string body = encode(symmetric ? kHs256Header : kEdDsaHeader) + "." + encode(payload.dump());

    return body + "." + encode(symmetric ? hmac(keys.secret, body) : ed_sign(keys.private_key, body));
}

/**
 * Does the text look like a signed token
 */
bool ansekai::players::signed_token(std::string_view token)
{
    return token.contains('.');
}

/**
 * Check a signed token of any type
 */
TokenCheck ansekai::players::check_token(std::string_view token, const TokenKeys &keys, std::string_view game_id, int64_t now)
{
    return token.starts_with(kPasetoHeader) ? check_paseto(token, keys, game_id, now) : check_jwt(token, keys, game_id, now);
}
