#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/response.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>

// The API of Paddle Billing, the seller of the plans: it keeps the cards, the invoices and the taxes
namespace ansekai::billing::paddle
{
    struct Answer
    {
        long status = 0;     // 0 when Paddle couldn't be reached
        nlohmann::json body; // data on success, error on failure, as Paddle sent them
        bool more = false;   // Of a list: another page comes after the last id of this one
    };

    void configure(const core::Config &config);

    // sandbox or production: what the admin picked, or the one of the env file before that
    std::string environment();

    // Has an environment what it takes to sell: a key for the API and the secret of its webhook. The prices come on top
    bool has_keys(const std::string &environment);

    // Call the API of the environment in use with its key, a body only goes with POST and PATCH
    Answer call(std::string_view method, const std::string &path, const nlohmann::json &body = nullptr);

    // The same in the environment given, the admin types the prices of one that may not be in use
    Answer call_in(const std::string &environment, std::string_view method, const std::string &path, const nlohmann::json &body = nullptr);

    // Did the last call get no answer at all, less than a minute ago
    bool silent();

    // The words of an answer that failed, for the log and the people who look at it
    std::string problem(const Answer &answer);

    // A place among the requests that wait for Paddle. A call takes up to 20 seconds when it hangs, and each of these requests holds a thread that serves
    // everybody. So only a few wait at once, the next one is told to come back
    class Place
    {
    public:
        // Take a place when one is free
        Place();

        // Destructor
        ~Place();

        Place(const Place &) = delete;
        Place &operator=(const Place &) = delete;

        const bool taken;
    };

    // The answer without a place, and the one when Paddle refused
    http::Response busy();
    http::Response failed(const Answer &answer);

    // Did Paddle send this body: the Paddle-Signature header holds a time and HMAC-SHA256 of the time, a colon and the raw body
    // A signature older than the tolerance is refused, a copy of an old event can't come back later
    // why tells a refusal for the log, never anything of the secret
    bool signed_by_paddle(std::string_view header, std::string_view body, const std::string &secret, int64_t now_seconds, std::string *why = nullptr);
} // namespace ansekai::billing::paddle
