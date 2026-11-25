#include "ansekai/billing/paddle.hpp"

#include "ansekai/auth/crypto.hpp"

#include <curl/curl.h>

#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>

/**
 * Usings
 */
using ansekai::billing::paddle::Answer;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr long kTimeoutSeconds = 20; // A change that charges a card at once takes Paddle longer than a read
constexpr int64_t kSignatureTolerance = 300; // Seconds, events are taken once by their id so a late retry can't do harm

namespace
{
    std::string base_url;
    std::string api_key;

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);
        return size * count;
    }
} // namespace

/**
 * Remember where Paddle is and the key of this server
 */
void ansekai::billing::paddle::configure(const core::Config &config)
{
    base_url = !config.paddle_api_url.empty() ? config.paddle_api_url
               : config.paddle_environment == "production" ? "https://api.paddle.com"
                                                           : "https://sandbox-api.paddle.com";
    api_key = config.paddle_api_key;
}

/**
 * Call the API
 */
Answer ansekai::billing::paddle::call(std::string_view method, const std::string &path, const json &body)
{
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    std::string url = base_url + path;
    std::string request_body = body.is_null() ? "" : body.dump();
    std::string authorization = "Authorization: Bearer " + api_key;
    std::string response;
    curl_slist *headers = nullptr;

    headers = curl_slist_append(headers, authorization.c_str());
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Paddle-Version: 1");

    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> header_list(headers, curl_slist_free_all);
    std::string verb(method);

    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, header_list.get());
    curl_easy_setopt(curl.get(), CURLOPT_CUSTOMREQUEST, verb.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &response);

    if (verb != "GET")
    {
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, request_body.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(request_body.size()));
    }

    Answer answer;
    CURLcode result = curl_easy_perform(curl.get());

    if (result != CURLE_OK)
    {
        std::cerr << "paddle " << verb << " " << path << " failed: " << curl_easy_strerror(result) << std::endl;
        return answer;
    }

    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &answer.status);
    json parsed = json::parse(response, nullptr, false);

    if (parsed.is_object())
    {
        answer.body = answer.status / 100 == 2 ? parsed.value("data", json(nullptr)) : parsed.value("error", json(nullptr));
    }

    if (answer.status / 100 != 2)
    {
        std::cerr << "paddle " << verb << " " << path << " answered " << answer.status << ": " << problem(answer) << std::endl;
    }

    return answer;
}

/**
 * Words of a failed answer
 */
std::string ansekai::billing::paddle::problem(const Answer &answer)
{
    if (answer.status == 0)
    {
        return "Paddle couldn't be reached";
    }

    if (answer.body.is_object() && answer.body.contains("detail") && answer.body["detail"].is_string())
    {
        std::string words = answer.body["detail"].get<std::string>();

        // A request Paddle refused names every field it didn't take and why
        if (answer.body.contains("errors") && answer.body["errors"].is_array())
        {
            for (const auto &error : answer.body["errors"])
            {
                if (error.is_object())
                {
                    words += " " + error.value("field", std::string("?")) + ": " + error.value("message", std::string("?")) + ".";
                }
            }
        }

        return words;
    }

    return "Paddle answered " + std::to_string(answer.status);
}

/**
 * Check the signature of a webhook
 */
bool ansekai::billing::paddle::signed_by_paddle(std::string_view header, std::string_view body, const std::string &secret, int64_t now_seconds)
{
    std::string_view time;
    std::vector<std::string_view> signatures;

    // ts=1671552777;h1=eb4d...; a new secret during a rotation adds another h1
    while (!header.empty())
    {
        std::size_t end = header.find(';');
        std::string_view part = header.substr(0, end);
        std::size_t equals = part.find('=');

        if (equals != std::string_view::npos)
        {
            std::string_view name = part.substr(0, equals);
            std::string_view value = part.substr(equals + 1);

            if (name == "ts")
            {
                time = value;
            }
            else if (name == "h1")
            {
                signatures.push_back(value);
            }
        }

        header = end == std::string_view::npos ? std::string_view() : header.substr(end + 1);
    }

    if (secret.empty() || time.empty() || time.size() > 12 || signatures.empty() || time.find_first_not_of("0123456789") != std::string_view::npos)
    {
        return false;
    }

    if (std::llabs(now_seconds - std::stoll(std::string(time))) > kSignatureTolerance)
    {
        return false;
    }

    std::string expected = ansekai::auth::hmac_sha256_hex(secret, std::string(time) + ":" + std::string(body));

    for (std::string_view signature : signatures)
    {
        if (ansekai::auth::same_text(signature, expected))
        {
            return true;
        }
    }

    return false;
}
