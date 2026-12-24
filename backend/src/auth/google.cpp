#include "ansekai/auth/google.hpp"

#include "ansekai/core/json.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using Config = ansekai::core::Config;
using GoogleProfile = ansekai::auth::GoogleProfile;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr const char *kAuthorizeUrl = "https://accounts.google.com/o/oauth2/v2/auth";
constexpr long kTimeoutSeconds = 10;

namespace
{
    std::string escape(const std::string &text)
    {
        std::unique_ptr<char, decltype(&curl_free)> escaped(curl_easy_escape(nullptr, text.c_str(), 0), curl_free);

        return escaped ? escaped.get() : "";
    }

    std::string redirect_uri(const Config &config)
    {
        return config.public_url + "/api/auth/google/callback";
    }

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);

        return size * count;
    }

    // Post a form and get the body of a 200 response
    std::optional<std::string> post_form(const std::string &url, const std::string &form)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string body;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, form.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body);

        long status = 0;
        CURLcode result = curl_easy_perform(curl.get());

        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);

        if (result != CURLE_OK || status != 200)
        {
            std::cerr << "google token request failed: " << curl_easy_strerror(result) << " status " << status << std::endl;
            return std::nullopt;
        }

        return body;
    }

    // Read the middle part of a JWT
    std::optional<json> jwt_claims(std::string_view token)
    {
        std::size_t first = token.find('.');
        std::size_t second = token.find('.', first + 1);

        if (first == std::string_view::npos || second == std::string_view::npos)
        {
            return std::nullopt;
        }

        std::string payload(token.substr(first + 1, second - first - 1));

        std::ranges::replace(payload, '-', '+');
        std::ranges::replace(payload, '_', '/');
        payload.append((4 - payload.size() % 4) % 4, '=');

        std::vector<unsigned char> decoded(payload.size());
        int size = EVP_DecodeBlock(decoded.data(), reinterpret_cast<const unsigned char *>(payload.data()), static_cast<int>(payload.size()));

        if (size < 0)
        {
            return std::nullopt;
        }

        // The decoder counts padding as bytes, JSON ends at the closing brace
        size -= static_cast<int>(std::ranges::count(payload, '='));

        return ansekai::core::parse_json({reinterpret_cast<const char *>(decoded.data()), static_cast<std::size_t>(size)});
    }
} // namespace

/**
 * Get the page of Google that asks the user
 */
std::string ansekai::auth::google_login_url(const Config &config, const std::string &state)
{
    return std::format("{}?client_id={}&redirect_uri={}&response_type=code&scope=openid%20email%20profile&state={}&prompt=select_account",
                       kAuthorizeUrl, escape(config.google_client_id), escape(redirect_uri(config)), escape(state));
}

/**
 * Trade the code of the callback for the profile
 */
std::optional<GoogleProfile> ansekai::auth::google_profile(const Config &config, const std::string &code)
{
    std::string form = std::format("grant_type=authorization_code&code={}&client_id={}&client_secret={}&redirect_uri={}",
                                   escape(code), escape(config.google_client_id), escape(config.google_client_secret),
                                   escape(redirect_uri(config)));

    auto body = post_form(config.google_token_url, form);
    if (!body)
    {
        return std::nullopt;
    }

    json response = ansekai::core::parse_json(*body);
    if (!response.is_object() || !response.contains("id_token") || !response["id_token"].is_string())
    {
        return std::nullopt;
    }

    // The token came straight from Google over TLS, so its signature doesn't need another check
    auto claims = jwt_claims(response["id_token"].get_ref<const std::string &>());
    if (!claims || !claims->is_object())
    {
        return std::nullopt;
    }

    auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

    std::string issuer = claims->value("iss", "");
    bool issuer_ok = issuer == "https://accounts.google.com" || issuer == "accounts.google.com";

    if (!issuer_ok || claims->value("aud", "") != config.google_client_id || claims->value("exp", int64_t(0)) <= now)
    {
        return std::nullopt;
    }

    // Google also serves accounts of other domains, their emails can be unverified
    if (!claims->value("email_verified", false) || claims->value("sub", "").empty() || claims->value("email", "").empty())
    {
        return std::nullopt;
    }

    return GoogleProfile{claims->value("sub", ""), claims->value("email", ""), claims->value("name", "")};
}
