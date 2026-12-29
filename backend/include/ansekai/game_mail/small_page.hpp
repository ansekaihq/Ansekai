#pragma once

#include "ansekai/http/router.hpp"

#include <string>
#include <string_view>

// The small pages behind the links in mails. Whoever opens one is no user of ours, so nothing on it leads anywhere, runs anything or stays in a cache
namespace ansekai::game_mail
{
    http::Response small_page(int status, bool tr, std::string_view title, std::string_view inside);

    // One question with its button. The name and the value are what the form sends, the texts are clean ones
    std::string small_form(std::string_view token, std::string_view title, std::string_view text, std::string_view wish, std::string_view label, bool quiet);

    bool wants_turkish(const http::Request &request);
} // namespace ansekai::game_mail
