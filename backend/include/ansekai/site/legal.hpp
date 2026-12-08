#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>

// The terms, the privacy policy and the refund policy: the pages live in the frontend, what was accepted is kept here
namespace ansekai::site
{
    // The day the legal pages last changed, an acceptance keeps the version it took
    inline constexpr std::string_view kTermsVersion = "2026-12-08";

    // Did the request tick the box of the terms, only a true counts
    bool accepted_terms(const nlohmann::json &body);

    // Keep that someone accepted the terms: who, at a sign up or a purchase, which version and from where
    void record_acceptance(db::Database &database, const std::string &user_id, const std::string &email, std::string_view kind, const std::string &detail,
                           const std::string &ip);
} // namespace ansekai::site
