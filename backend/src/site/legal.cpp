#include "ansekai/site/legal.hpp"

/**
 * Read the box of the terms
 */
bool ansekai::site::accepted_terms(const nlohmann::json &body)
{
    auto box = body.is_object() ? body.find("acceptTerms") : body.end();

    return box != body.end() && box->is_boolean() && box->get<bool>();
}

/**
 * Keep an acceptance of the terms
 */
void ansekai::site::record_acceptance(db::Database &database, const std::string &user_id, const std::string &email, std::string_view kind, const std::string &detail,
                                      const std::string &ip)
{
    database.query("INSERT INTO terms_acceptances (user_id, email, kind, version, detail, ip) VALUES ($1::uuid, $2, $3, $4, $5, $6)",
                   {user_id.empty() ? db::Value() : db::Value(user_id), email, std::string(kind), std::string(kTermsVersion), detail, ip});
}
