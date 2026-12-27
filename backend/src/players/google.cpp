#include "ansekai/players/google.hpp"

#include "ansekai/core/json.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>

#include <algorithm>
#include <chrono>
#include <charconv>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>

/**
 * Usings
 */
using ansekai::players::GoogleAccount;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr long kTimeoutSeconds = 10;
constexpr std::chrono::seconds kDefaultKeyLife{3600};       // When Google names no max-age
constexpr std::chrono::seconds kRefetchGap{60};             // A token with an unknown key fetches again at most this often
constexpr std::string_view kRs256Header = "RS256";

namespace
{
    using KeyPointer = std::shared_ptr<EVP_PKEY>;

    struct Keys
    {
        std::map<std::string, KeyPointer> by_id;
        Clock::time_point expires{};
        Clock::time_point fetched{};
    };

    std::mutex keys_mutex;  // Guards keys and keys_url
    std::mutex fetch_mutex; // One fetch at a time, the others wait for it and not for the lock of the keys
    Keys keys;
    std::string keys_url;

    const unsigned char *bytes(std::string_view text)
    {
        return reinterpret_cast<const unsigned char *>(text.data());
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

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);

        return size * count;
    }

    // How long Google says the keys stay, from the max-age of Cache-Control
    std::chrono::seconds key_life(const std::string &headers)
    {
        std::string lower(headers);
        std::ranges::transform(lower, lower.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

        std::size_t at = lower.find("max-age=");
        int seconds = 0;

        if (at == std::string::npos || std::from_chars(lower.data() + at + 8, lower.data() + lower.size(), seconds).ec != std::errc() || seconds <= 0)
        {
            return kDefaultKeyLife;
        }

        return std::chrono::seconds(seconds);
    }

    KeyPointer rsa_key(std::string_view modulus, std::string_view exponent)
    {
        std::unique_ptr<BIGNUM, decltype(&BN_free)> n(BN_bin2bn(bytes(modulus), static_cast<int>(modulus.size()), nullptr), BN_free);
        std::unique_ptr<BIGNUM, decltype(&BN_free)> e(BN_bin2bn(bytes(exponent), static_cast<int>(exponent.size()), nullptr), BN_free);
        std::unique_ptr<OSSL_PARAM_BLD, decltype(&OSSL_PARAM_BLD_free)> builder(OSSL_PARAM_BLD_new(), OSSL_PARAM_BLD_free);

        if (!n || !e || !builder || !OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_N, n.get()) ||
            !OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_E, e.get()))
        {
            return nullptr;
        }

        std::unique_ptr<OSSL_PARAM, decltype(&OSSL_PARAM_free)> params(OSSL_PARAM_BLD_to_param(builder.get()), OSSL_PARAM_free);
        std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr), EVP_PKEY_CTX_free);
        EVP_PKEY *key = nullptr;

        if (!params || !context || EVP_PKEY_fromdata_init(context.get()) <= 0 ||
            EVP_PKEY_fromdata(context.get(), &key, EVP_PKEY_PUBLIC_KEY, params.get()) <= 0)
        {
            return nullptr;
        }

        return KeyPointer(key, EVP_PKEY_free);
    }

    // Read the keys from Google, empty means that the fetch failed and the old ones stay
    std::optional<Keys> fetch_keys(const std::string &url)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string body;
        std::string headers;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body);
        curl_easy_setopt(curl.get(), CURLOPT_HEADERFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_HEADERDATA, &headers);

        long status = 0;
        CURLcode result = curl_easy_perform(curl.get());

        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);

        if (result != CURLE_OK || status != 200)
        {
            std::cerr << "google keys request failed: " << curl_easy_strerror(result) << " status " << status << std::endl;
            return std::nullopt;
        }

        json document = ansekai::core::parse_json(body);

        if (!document.is_object() || !document.contains("keys") || !document["keys"].is_array())
        {
            return std::nullopt;
        }

        Keys fetched;
        auto now = Clock::now();

        fetched.fetched = now;
        fetched.expires = now + key_life(headers);

        for (const auto &entry : document["keys"])
        {
            if (!entry.is_object() || entry.value("kty", "") != "RSA" || entry.value("kid", "").empty())
            {
                continue;
            }

            auto modulus = decode(entry.value("n", ""));
            auto exponent = decode(entry.value("e", ""));

            if (modulus && exponent && !modulus->empty() && !exponent->empty())
            {
                if (auto key = rsa_key(*modulus, *exponent))
                {
                    fetched.by_id[entry.value("kid", "")] = std::move(key);
                }
            }
        }

        return fetched;
    }

    KeyPointer cached_key(const std::string &id, bool &stale, bool &may_refetch)
    {
        std::lock_guard lock(keys_mutex);
        auto now = Clock::now();

        stale = now >= keys.expires;
        may_refetch = now >= keys.fetched + kRefetchGap;

        auto found = keys.by_id.find(id);

        return found == keys.by_id.end() ? nullptr : found->second;
    }

    // Get the key of an id, Google turns its keys every few days so an unknown id fetches them again
    KeyPointer google_key(const std::string &id)
    {
        bool stale = false;
        bool may_refetch = false;

        if (auto key = cached_key(id, stale, may_refetch); key && !stale)
        {
            return key;
        }

        std::lock_guard fetching(fetch_mutex);

        // Another thread may have fetched them while this one waited
        auto key = cached_key(id, stale, may_refetch);

        if ((key && !stale) || (!stale && !may_refetch))
        {
            return key;
        }

        std::string url;
        {
            std::lock_guard lock(keys_mutex);
            url = keys_url;
        }

        auto fetched = fetch_keys(url);
        std::lock_guard lock(keys_mutex);

        if (fetched)
        {
            keys = std::move(*fetched);
        }
        else
        {
            // Google can't be reached, the old keys keep working and the next try waits a while
            keys.fetched = Clock::now();
            keys.expires = std::max(keys.expires, keys.fetched + kRefetchGap);
        }

        auto found = keys.by_id.find(id);

        return found == keys.by_id.end() ? nullptr : found->second;
    }

    bool rs256_verify(EVP_PKEY *key, std::string_view data, std::string_view signature)
    {
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);

        return context && EVP_DigestVerifyInit(context.get(), nullptr, EVP_sha256(), nullptr, key) == 1 &&
               EVP_DigestVerify(context.get(), bytes(signature), signature.size(), bytes(data), data.size()) == 1;
    }
} // namespace

/**
 * Where the public keys of Google are read
 */
void ansekai::players::set_google_keys_url(std::string url)
{
    std::lock_guard lock(keys_mutex);

    keys_url = std::move(url);
    keys = {};
}

/**
 * Check an ID token that Google made for one of the clients
 */
std::optional<GoogleAccount> ansekai::players::verify_google_token(std::string_view token, const std::vector<std::string> &client_ids)
{
    std::size_t first = token.find('.');
    std::size_t second = token.find('.', first + 1);

    if (client_ids.empty() || first == std::string_view::npos || second == std::string_view::npos || token.find('.', second + 1) != std::string_view::npos)
    {
        return std::nullopt;
    }

    auto header_text = decode(token.substr(0, first));
    auto payload = decode(token.substr(first + 1, second - first - 1));
    auto signature = decode(token.substr(second + 1));

    if (!header_text || !payload || !signature)
    {
        return std::nullopt;
    }

    // Only RS256, a token can't pick a weaker algorithm or none
    json header = ansekai::core::parse_json(*header_text);

    if (!header.is_object() || header.value("alg", "") != kRs256Header || header.value("kid", "").empty())
    {
        return std::nullopt;
    }

    auto key = google_key(header.value("kid", ""));

    if (!key || !rs256_verify(key.get(), token.substr(0, second), *signature))
    {
        return std::nullopt;
    }

    json claims = ansekai::core::parse_json(*payload);

    if (!claims.is_object())
    {
        return std::nullopt;
    }

    auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    auto expires = claims.contains("exp") && claims["exp"].is_number_integer() ? claims["exp"].get<int64_t>() : int64_t(0);

    std::string issuer = claims.value("iss", "");
    bool issuer_ok = issuer == "https://accounts.google.com" || issuer == "accounts.google.com";
    bool audience_ok = claims.contains("aud") && claims["aud"].is_string() && std::ranges::contains(client_ids, claims["aud"].get<std::string>());

    if (!issuer_ok || !audience_ok || expires <= now)
    {
        return std::nullopt;
    }

    // Google also serves accounts of other domains, their emails can be unverified
    bool verified = claims.contains("email_verified") && claims["email_verified"].is_boolean() && claims["email_verified"].get<bool>();
    std::string subject = claims.contains("sub") && claims["sub"].is_string() ? claims["sub"].get<std::string>() : "";
    std::string email = claims.contains("email") && claims["email"].is_string() ? claims["email"].get<std::string>() : "";

    if (!verified || subject.empty() || email.empty())
    {
        return std::nullopt;
    }

    // An account of Google may carry an address at another provider, checked once and long ago. Google is the one to say whose an address is for its own domain
    // and for the companies whose mail it runs, those have a name of a domain in the token
    std::string company = claims.contains("hd") && claims["hd"].is_string() ? claims["hd"].get<std::string>() : "";
    std::string domain = email.substr(email.rfind('@') + 1);
    std::ranges::transform(domain, domain.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

    return GoogleAccount{subject, email, expires, domain == "gmail.com" || (!company.empty() && domain == company)};
}
