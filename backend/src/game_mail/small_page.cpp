#include "ansekai/game_mail/small_page.hpp"

#include "ansekai/game_mail/template.hpp"

#include <format>

/**
 * Usings
 */
using ansekai::http::Request;
using ansekai::http::Response;

/**
 * One small page
 */
Response ansekai::game_mail::small_page(int status, bool tr, std::string_view title, std::string_view inside)
{
    std::string body = std::format("<!doctype html><html lang=\"{}\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>{}</title><style>"
                                   "body{{margin:0;min-height:100vh;display:grid;place-items:center;background:#f6f3ee;color:#17151f;font:16px/1.5 -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Arial,sans-serif}}"
                                   "main{{box-sizing:border-box;width:100%;max-width:520px;padding:20px}}h1{{margin:0 0 6px;font-size:26px;line-height:1.2}}p{{margin:0;color:#5d5966}}"
                                   "form{{display:flex;gap:16px;align-items:center;justify-content:space-between;margin:14px 0 0;padding:18px 20px;border-radius:20px;background:#fff}}"
                                   "form div{{min-width:0;overflow-wrap:anywhere}}b{{display:block}}small{{color:#5d5966;font-size:14px}}"
                                   "button{{flex:none;min-height:44px;padding:0 20px;border:0;border-radius:999px;background:#17151f;color:#fff;font:inherit;font-weight:600;cursor:pointer}}"
                                   "button.back{{background:#ece7de;color:#17151f}}button:focus-visible{{outline:3px solid #5b4bff;outline-offset:2px}}.note{{margin:16px 4px 0;font-size:14px}}"
                                   "</style></head><body><main>{}</main></body></html>",
                                   tr ? "tr" : "en", ansekai::game_mail::html_text(title), inside);

    return {.status = status,
            .content_type = "text/html; charset=utf-8",
            .body = std::move(body),
            .headers = {{"Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'"},
                        {"X-Content-Type-Options", "nosniff"},
                        {"Referrer-Policy", "same-origin"},
                        {"X-Robots-Tag", "noindex"},
                        {"Cache-Control", "no-store"}}};
}

/**
 * One question
 */
std::string ansekai::game_mail::small_form(std::string_view token, std::string_view title, std::string_view text, std::string_view wish, std::string_view label, bool quiet)
{
    return std::format("<form method=\"post\" action=\"?t={}\"><div><b>{}</b><small>{}</small></div><button name=\"wish\" value=\"{}\"{}>{}</button></form>", token, title, text, wish,
                       quiet ? " class=\"back\"" : "", label);
}

/**
 * The language of a visitor
 */
bool ansekai::game_mail::wants_turkish(const Request &request)
{
    return request.header("Accept-Language").starts_with("tr");
}
