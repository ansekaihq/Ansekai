#include "ansekai/billing/paddle.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/site/site.hpp"

#include <curl/curl.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <semaphore>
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
constexpr int kPlaces = 3; // Requests that wait for Paddle at once, each holds a thread of the server

namespace
{
    struct Endpoint
    {
        std::string base_url;
        std::string api_key;
        bool keys = false; // Its webhook has a secret too
    };

    Endpoint sandbox;
    Endpoint production;
    std::string fallback = "sandbox";

    constexpr std::chrono::seconds kSilentFor(60);
    std::atomic<std::chrono::steady_clock::rep> no_answer_at = 0; // When a call got no answer, 0 once one got one

    std::counting_semaphore<kPlaces> places(kPlaces);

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
    // The tests give one fake Paddle for both
    auto endpoint = [&config](const char *address, const core::Config::PaddleAccount &given)
    {
        return Endpoint{config.paddle_api_url.empty() ? address : config.paddle_api_url, given.api_key,
                        !given.api_key.empty() && given.webhook_secret.find_first_not_of(" \t\r\n") != std::string::npos};
    };

    sandbox = endpoint("https://sandbox-api.paddle.com", config.paddle_sandbox);
    production = endpoint("https://api.paddle.com", config.paddle_production);
    fallback = config.paddle_environment;
}

/**
 * Are the keys of an environment there
 */
bool ansekai::billing::paddle::has_keys(const std::string &environment)
{
    return (environment == "production" ? production : sandbox).keys;
}

/**
 * The environment in use
 */
std::string ansekai::billing::paddle::environment()
{
    // A copy: the settings can be loaded again while this runs
    std::string picked = ansekai::site::settings()->paddle_environment;

    return picked.empty() ? fallback : picked;
}

/**
 * Call the API
 */
Answer ansekai::billing::paddle::call(std::string_view method, const std::string &path, const json &body)
{
    return call_in(environment(), method, path, body);
}

/**
 * Call the API of one environment
 */
Answer ansekai::billing::paddle::call_in(const std::string &environment, std::string_view method, const std::string &path, const json &body)
{
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    const Endpoint &endpoint = environment == "production" ? production : sandbox;
    std::string url = endpoint.base_url + path;
    std::string request_body = body.is_null() ? "" : body.dump();
    std::string authorization = "Authorization: Bearer " + endpoint.api_key;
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
        no_answer_at = std::chrono::steady_clock::now().time_since_epoch().count();
        return answer;
    }

    no_answer_at = 0;

    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &answer.status);
    json parsed = ansekai::core::parse_json(response);

    if (parsed.is_object())
    {
        answer.body = answer.status / 100 == 2 ? parsed.value("data", json(nullptr)) : parsed.value("error", json(nullptr));

        const json pages = parsed.contains("meta") && parsed["meta"].is_object() ? parsed["meta"].value("pagination", json(nullptr)) : json(nullptr);

        answer.more = pages.is_object() && pages.value("has_more", json(false)) == json(true);
    }

    if (answer.status / 100 != 2)
    {
        std::cerr << "paddle " << verb << " " << path << " answered " << answer.status << ": " << problem(answer) << std::endl;
    }

    return answer;
}

/**
 * Did the last call get no answer
 */
bool ansekai::billing::paddle::silent()
{
    auto at = no_answer_at.load();

    return at != 0 && std::chrono::steady_clock::now().time_since_epoch() - std::chrono::steady_clock::duration(at) < kSilentFor;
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
 * Take a place among the requests that wait for Paddle
 */
ansekai::billing::paddle::Place::Place() : taken(places.try_acquire())
{
}

/**
 * Destructor
 */
ansekai::billing::paddle::Place::~Place()
{
    if (taken)
    {
        places.release();
    }
}

/**
 * The answer when nobody more can wait for Paddle
 */
ansekai::http::Response ansekai::billing::paddle::busy()
{
    return {.status = 503,
            .body = json{{"error", "paddle_busy"}, {"message", "Paddle takes long to answer right now. Try again in a minute."}}.dump(),
            .headers = {{"Retry-After", "30"}}};
}

/**
 * The answer when Paddle refused
 */
ansekai::http::Response ansekai::billing::paddle::failed(const Answer &answer)
{
    return {.status = 502, .body = json{{"error", "paddle_error"}, {"message", problem(answer)}}.dump()};
}

/**
 * Check the signature of a webhook
 */
bool ansekai::billing::paddle::signed_by_paddle(std::string_view header, std::string_view body, const std::string &secret, int64_t now_seconds, std::string *why)
{
    auto refuse = [why](std::string reason)
    {
        if (why != nullptr)
        {
            *why = std::move(reason);
        }

        return false;
    };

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

    if (secret.empty())
    {
        return refuse("no webhook secret is set");
    }

    if (time.empty() || time.size() > 12 || signatures.empty() || time.find_first_not_of("0123456789") != std::string_view::npos)
    {
        return refuse("the Paddle-Signature header is missing or isn't ts=...;h1=...");
    }

    if (int64_t away = now_seconds - std::stoll(std::string(time)); std::llabs(away) > kSignatureTolerance)
    {
        return refuse("the signature was made " + std::to_string(away) + " seconds away from the clock of this server");
    }

    std::string expected = ansekai::auth::hmac_sha256_hex(secret, std::string(time) + ":" + std::string(body));

    for (std::string_view signature : signatures)
    {
        if (ansekai::auth::same_text(signature, expected))
        {
            return true;
        }
    }

    return refuse("no signature matches: the secret isn't the one of this destination, or the body changed on its way");
}
