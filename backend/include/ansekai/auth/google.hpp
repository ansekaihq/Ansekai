#pragma once

#include "ansekai/core/config.hpp"

#include <optional>
#include <string>

namespace ansekai::auth
{
    struct GoogleProfile
    {
        std::string id;
        std::string email;
        std::string name;
    };

    // Get the page of Google that asks the user
    std::string google_login_url(const core::Config &config, const std::string &state);

    // Trade the code of the callback for the profile, empty means that Google refused it
    std::optional<GoogleProfile> google_profile(const core::Config &config, const std::string &code);
} // namespace ansekai::auth
