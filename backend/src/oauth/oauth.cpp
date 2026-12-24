#include "ansekai/oauth/oauth.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::auth::User;
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::Row;
using ansekai::http::error_response;
using ansekai::http::redirect_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::oauth::Access;
using json = nlohmann::json;

/**
 * Pieces of queries
 */

// A list of a JSON parameter as an array of Postgres
#define ANSEKAI_LIST(parameter) "ARRAY(SELECT jsonb_array_elements_text(" parameter "::jsonb))"

/**
 * Constants
 */
constexpr std::string_view kAccessPrefix = "ansekai_at_";
constexpr std::string_view kRefreshPrefix = "ansekai_rt_";
constexpr std::string_view kClientPrefix = "ansekai_client_";
constexpr std::string_view kSecretPrefix = "ansekai_cs_";
constexpr std::size_t kSecretBytes = 32;
constexpr int kAccessSeconds = 60 * 60;
constexpr int kRefreshDays = 30;
constexpr int kCodeSeconds = 60;
constexpr int kRequestMinutes = 10;
constexpr std::size_t kMaxNameSize = 100;
constexpr std::size_t kMaxUriSize = 500;
constexpr std::size_t kMaxRedirects = 10;
constexpr std::size_t kMaxStateSize = 500;

// Every scope a program can ask for, the consent page tells the user what each one means
constexpr std::array<std::string_view, 12> kScopes = {"games:read", "games:write", "code:read",   "code:write",   "code:publish", "code:delete",
                                                      "data:read",  "data:write",  "players:read", "players:write", "metrics:read", "logs:read"};

namespace
{
    struct Route
    {
        std::string_view method;
        std::string_view path;
        std::string_view scope;
    };

    // Every route of the panel an access token reaches, and the scope it needs
    // Deleting a game, its secrets, the account and everything of the admin stay for a signed in owner
    constexpr std::array<Route, 70> kRoutes = {{
        {"GET", "/api/games", "games:read"},
        {"GET", "/api/game", "games:read"},
        {"GET", "/api/game/usage", "games:read"},
        {"GET", "/api/game/rooms/regions", "games:read"},
        {"POST", "/api/games", "games:write"},
        {"POST", "/api/game/module", "games:write"},
        {"POST", "/api/game/auth-method", "games:write"},
        {"POST", "/api/game/limits", "games:write"},
        {"POST", "/api/game/sdks", "games:write"},
        {"POST", "/api/game/cache/settings", "games:write"},
        {"POST", "/api/game/storage/settings", "games:write"},
        {"POST", "/api/game/data/rules", "games:write"},
        {"POST", "/api/game/realtime/rules", "games:write"},
        {"POST", "/api/game/rooms/regions", "games:write"},
        {"POST", "/api/game/plugins/settings", "games:write"},
        {"GET", "/api/game/plugins", "code:read"},
        {"GET", "/api/game/plugin", "code:read"},
        {"GET", "/api/game/loops", "code:read"},
        {"GET", "/api/game/loop", "code:read"},
        {"GET", "/api/game/rooms", "code:read"},
        {"GET", "/api/game/room-template", "code:read"},
        {"POST", "/api/game/plugins/create", "code:write"},
        {"POST", "/api/game/plugins/save", "code:write"},
        {"POST", "/api/game/plugins/test", "code:write"},
        {"POST", "/api/game/loops/create", "code:write"},
        {"POST", "/api/game/loops/save", "code:write"},
        {"POST", "/api/game/loops/test", "code:write"},
        {"POST", "/api/game/rooms/templates/create", "code:write"},
        {"POST", "/api/game/rooms/templates/save", "code:write"},
        {"POST", "/api/game/plugins/publish", "code:publish"},
        {"POST", "/api/game/plugins/rollback", "code:publish"},
        {"POST", "/api/game/plugins/enable", "code:publish"},
        {"POST", "/api/game/loops/publish", "code:publish"},
        {"POST", "/api/game/loops/rollback", "code:publish"},
        {"POST", "/api/game/loops/start", "code:publish"},
        {"POST", "/api/game/loops/stop", "code:publish"},
        {"POST", "/api/game/loops/rate", "code:publish"},
        {"POST", "/api/game/rooms/templates/publish", "code:publish"},
        {"POST", "/api/game/rooms/templates/rollback", "code:publish"},
        {"POST", "/api/game/rooms/open", "code:publish"},
        {"POST", "/api/game/rooms/close", "code:publish"},
        {"POST", "/api/game/plugins/delete", "code:delete"},
        {"POST", "/api/game/loops/delete", "code:delete"},
        {"POST", "/api/game/rooms/templates/delete", "code:delete"},
        {"GET", "/api/game/data", "data:read"},
        {"GET", "/api/game/realtime", "data:read"},
        {"GET", "/api/game/cache", "data:read"},
        {"GET", "/api/game/storage", "data:read"},
        {"GET", "/api/game/content", "data:read"},
        {"POST", "/api/game/storage/url", "data:read"},
        {"POST", "/api/game/data/set", "data:write"},
        {"POST", "/api/game/data/delete", "data:write"},
        {"POST", "/api/game/realtime/set", "data:write"},
        {"POST", "/api/game/realtime/delete", "data:write"},
        {"POST", "/api/game/realtime/delete-tree", "data:write"},
        {"POST", "/api/game/cache/clear", "data:write"},
        {"POST", "/api/game/storage/update", "data:write"},
        {"POST", "/api/game/storage/delete", "data:write"},
        {"POST", "/api/game/storage/folder", "data:write"},
        {"POST", "/api/game/storage/folder/delete", "data:write"},
        {"POST", "/api/game/storage/folder/move", "data:write"},
        {"POST", "/api/game/content/save", "data:write"},
        {"POST", "/api/game/content/publish", "data:write"},
        {"POST", "/api/game/content/rollback", "data:write"},
        {"POST", "/api/game/content/versions/delete", "data:write"},
        {"GET", "/api/game/players", "players:read"},
        {"POST", "/api/game/player/delete", "players:write"},
        {"POST", "/api/game/player/reset-password", "players:write"},
        {"POST", "/api/game/player/reset-sessions", "players:write"},
        {"GET", "/api/game/metrics", "metrics:read"},
    }};

    std::string public_url;

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // Lists travel to and from Postgres as JSON, a text of an array built by hand would cut an item with a comma in two. A NULL list is empty here
    std::vector<std::string> list_of(const ansekai::db::Value &value)
    {
        return value ? json::parse(*value).get<std::vector<std::string>>() : std::vector<std::string>();
    }

    std::string list_text(const std::vector<std::string> &items)
    {
        return json(items).dump();
    }

    std::string joined(const std::vector<std::string> &items, char between)
    {
        std::string text;

        for (const std::string &item : items)
        {
            text += (text.empty() ? "" : std::string(1, between)) + item;
        }

        return text;
    }

    // Known scopes in the order of kScopes, empty when one is unknown
    std::optional<std::vector<std::string>> read_scopes(const std::vector<std::string> &asked)
    {
        std::vector<std::string> scopes;

        for (const std::string &scope : asked)
        {
            if (std::ranges::find(kScopes, scope) == kScopes.end())
            {
                return std::nullopt;
            }
        }

        for (std::string_view scope : kScopes)
        {
            if (std::ranges::find(asked, scope) != asked.end())
            {
                scopes.emplace_back(scope);
            }
        }

        return scopes;
    }

    std::vector<std::string> split_spaces(std::string_view text)
    {
        std::vector<std::string> parts;

        for (std::size_t start = 0; start < text.size();)
        {
            std::size_t end = text.find(' ', start);
            std::string_view part = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);

            if (!part.empty())
            {
                parts.emplace_back(part);
            }

            if (end == std::string_view::npos)
            {
                break;
            }

            start = end + 1;
        }

        return parts;
    }

    int hex_digit(char letter)
    {
        if (letter >= '0' && letter <= '9')
        {
            return letter - '0';
        }

        letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));

        return letter >= 'a' && letter <= 'f' ? letter - 'a' + 10 : -1;
    }

    // A value of a form body, + is a space and percent escapes are decoded
    std::string form_value(std::string_view body, std::string_view name)
    {
        for (std::size_t start = 0; start <= body.size();)
        {
            std::size_t end = body.find('&', start);
            std::string_view pair = body.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            std::size_t equals = pair.find('=');

            if (equals != std::string_view::npos && pair.substr(0, equals) == name)
            {
                std::string value;
                std::string_view raw = pair.substr(equals + 1);

                for (std::size_t index = 0; index < raw.size(); index++)
                {
                    if (raw[index] == '+')
                    {
                        value += ' ';
                    }
                    else if (raw[index] == '%' && index + 2 < raw.size() + 0 && hex_digit(raw[index + 1]) >= 0 && hex_digit(raw[index + 2]) >= 0)
                    {
                        value += static_cast<char>(hex_digit(raw[index + 1]) * 16 + hex_digit(raw[index + 2]));
                        index += 2;
                    }
                    else
                    {
                        value += raw[index];
                    }
                }

                return value;
            }

            if (end == std::string_view::npos)
            {
                break;
            }

            start = end + 1;
        }

        return "";
    }

    std::string escaped(std::string_view text)
    {
        constexpr std::string_view kHex = "0123456789ABCDEF";
        std::string out;

        for (unsigned char letter : text)
        {
            if (std::isalnum(letter) || letter == '-' || letter == '_' || letter == '.' || letter == '~')
            {
                out += static_cast<char>(letter);
            }
            else
            {
                out += '%';
                out += kHex[letter >> 4];
                out += kHex[letter & 15];
            }
        }

        return out;
    }

    std::string base64url(std::string_view bytes)
    {
        constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        std::string out;
        std::size_t index = 0;

        for (; index + 2 < bytes.size(); index += 3)
        {
            unsigned value = (static_cast<unsigned char>(bytes[index]) << 16) | (static_cast<unsigned char>(bytes[index + 1]) << 8) | static_cast<unsigned char>(bytes[index + 2]);

            out += kAlphabet[(value >> 18) & 63];
            out += kAlphabet[(value >> 12) & 63];
            out += kAlphabet[(value >> 6) & 63];
            out += kAlphabet[value & 63];
        }

        if (bytes.size() - index == 1)
        {
            unsigned value = static_cast<unsigned char>(bytes[index]) << 16;

            out += kAlphabet[(value >> 18) & 63];
            out += kAlphabet[(value >> 12) & 63];
        }
        else if (bytes.size() - index == 2)
        {
            unsigned value = (static_cast<unsigned char>(bytes[index]) << 16) | (static_cast<unsigned char>(bytes[index + 1]) << 8);

            out += kAlphabet[(value >> 18) & 63];
            out += kAlphabet[(value >> 12) & 63];
            out += kAlphabet[(value >> 6) & 63];
        }

        return out;
    }

    std::string base64_decoded(std::string_view text)
    {
        std::string out;
        unsigned value = 0;
        int bits = 0;

        for (char letter : text)
        {
            int digit = letter >= 'A' && letter <= 'Z'   ? letter - 'A'
                        : letter >= 'a' && letter <= 'z' ? letter - 'a' + 26
                        : letter >= '0' && letter <= '9' ? letter - '0' + 52
                        : letter == '+'                  ? 62
                        : letter == '/'                  ? 63
                                                         : -1;

            if (digit < 0)
            {
                continue;
            }

            value = (value << 6) | static_cast<unsigned>(digit);
            bits += 6;

            if (bits >= 8)
            {
                bits -= 8;
                out += static_cast<char>((value >> bits) & 255);
            }
        }

        return out;
    }

    // PKCE S256: the challenge is the SHA-256 of the verifier in base64url
    std::string challenge_of(std::string_view verifier)
    {
        std::string hex = ansekai::auth::sha256_hex(verifier);
        std::string bytes;

        for (std::size_t index = 0; index + 1 < hex.size(); index += 2)
        {
            bytes += static_cast<char>(hex_digit(hex[index]) * 16 + hex_digit(hex[index + 1]));
        }

        return base64url(bytes);
    }

    // RFC 7636: 43 to 128 unreserved letters
    bool good_verifier(std::string_view verifier)
    {
        return verifier.size() >= 43 && verifier.size() <= 128 &&
               std::ranges::all_of(verifier, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || letter == '-' || letter == '.' || letter == '_' || letter == '~'; });
    }

    // Where a program may send its user back: its own https page, a loopback address of a program on the machine, or the scheme of an app
    bool good_redirect(std::string_view uri)
    {
        if (uri.empty() || uri.size() > kMaxUriSize || uri.find('#') != std::string_view::npos)
        {
            return false;
        }

        // Nothing an address never has: a browser drops some of these or reads a backslash as a slash and lands somewhere else than what is shown
        if (std::ranges::any_of(uri, [](unsigned char letter) { return letter <= 0x20 || letter >= 0x7f || std::string_view("\"\\{}<>^`|").contains(static_cast<char>(letter)); }))
        {
            return false;
        }

        // A name before an @ isn't the host: https://ansekai.dev@evil.example/ or http://localhost:80@evil.example/ go to evil.example,
        // and the consent page would show the wrong one
        if (std::size_t start = uri.find("://"); start != std::string_view::npos && uri.substr(start + 3, uri.find_first_of("/?", start + 3) - start - 3).contains('@'))
        {
            return false;
        }

        if (uri.starts_with("https://"))
        {
            return uri.size() > 8;
        }

        for (std::string_view loopback : {"http://localhost:", "http://localhost/", "http://127.0.0.1:", "http://127.0.0.1/", "http://[::1]:", "http://[::1]/"})
        {
            if (uri.starts_with(loopback))
            {
                return true;
            }
        }

        std::size_t colon = uri.find(':');

        if (colon == std::string_view::npos || colon == 0 || !std::isalpha(static_cast<unsigned char>(uri[0])))
        {
            return false;
        }

        std::string scheme(uri.substr(0, colon));

        for (char &letter : scheme)
        {
            letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
        }

        bool letters = std::ranges::all_of(scheme, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || letter == '+' || letter == '-' || letter == '.'; });

        // A scheme that runs or reads something in the browser is never a way back
        return letters && scheme != "http" && scheme != "javascript" && scheme != "data" && scheme != "file" && scheme != "vbscript" && scheme != "blob" && scheme != "about";
    }

    // What the token is for: this server or its MCP endpoint, the default when a program doesn't say
    std::optional<std::string> read_resource(std::string_view resource)
    {
        std::string text(resource);

        while (text.size() > 1 && text.back() == '/')
        {
            text.pop_back();
        }

        if (text.empty())
        {
            return public_url + "/mcp";
        }

        return text == public_url || text == public_url + "/mcp" ? std::optional(text) : std::nullopt;
    }

    // Every answer of the token and register endpoints can be read by a program in a browser, none of them uses a cookie
    Response open_to_programs(Response response)
    {
        response.headers.emplace_back("Access-Control-Allow-Origin", "*");
        response.headers.emplace_back("Cache-Control", "no-store");

        return response;
    }

    Response preflight(const Request &)
    {
        return {.status = 204,
                .body = "",
                .headers = {{"Access-Control-Allow-Origin", "*"},
                            {"Access-Control-Allow-Methods", "GET, POST, OPTIONS"},
                            {"Access-Control-Allow-Headers", "Content-Type, Authorization, Mcp-Protocol-Version, Mcp-Session-Id"},
                            {"Access-Control-Max-Age", "86400"}}};
    }

    // An error of RFC 6749 that a program reads
    Response oauth_error(int status, std::string_view code, std::string_view description = "")
    {
        json body = {{"error", code}};

        if (!description.empty())
        {
            body["error_description"] = description;
        }

        return open_to_programs({.status = status, .body = body.dump()});
    }

    // Back to the program with the code or the error, iss tells it which server answered (RFC 9207)
    std::string back_to(std::string_view redirect, const std::vector<std::pair<std::string, std::string>> &values)
    {
        std::string uri(redirect);

        uri += uri.find('?') == std::string::npos ? '?' : '&';

        for (const auto &[name, value] : values)
        {
            if (!value.empty())
            {
                uri += name + "=" + escaped(value) + "&";
            }
        }

        return uri + "iss=" + escaped(public_url);
    }

    // The consent page shows an authorization it can't send back, like one of an unknown program
    Response consent_error(std::string_view code)
    {
        return redirect_response(public_url + "/connect?error=" + std::string(code));
    }

    // A form body or JSON, both reach the token endpoint
    std::string body_value(const Request &request, const json &body, const char *name)
    {
        return body.is_object() ? text_field(body, name) : form_value(request.body, name);
    }

    std::optional<std::string> bearer_token(const Request &request)
    {
        std::string_view header = request.header("Authorization");

        if (!header.starts_with("Bearer ") || !header.substr(7).starts_with(kAccessPrefix))
        {
            return std::nullopt;
        }

        return std::string(header.substr(7));
    }

    json games_json(Database &database, const std::string &user_id)
    {
        json games = json::array();

        for (const Row &row : database.query("SELECT id, name FROM games WHERE owner_id = $1 AND deleted_at IS NULL ORDER BY created_at", {user_id}))
        {
            games.push_back({{"id", *row[0]}, {"name", *row[1]}});
        }

        return games;
    }

    /**
     * Metadata
     */
    Response server_metadata(const Request &)
    {
        json scopes = json::array();

        for (std::string_view scope : kScopes)
        {
            scopes.push_back(scope);
        }

        return open_to_programs({.body = json{{"issuer", public_url},
                                              {"authorization_endpoint", public_url + "/oauth/authorize"},
                                              {"token_endpoint", public_url + "/oauth/token"},
                                              {"registration_endpoint", public_url + "/oauth/register"},
                                              {"revocation_endpoint", public_url + "/oauth/revoke"},
                                              {"scopes_supported", scopes},
                                              {"response_types_supported", {"code"}},
                                              {"grant_types_supported", {"authorization_code", "refresh_token"}},
                                              {"code_challenge_methods_supported", {"S256"}},
                                              {"token_endpoint_auth_methods_supported", {"none", "client_secret_post", "client_secret_basic"}},
                                              {"revocation_endpoint_auth_methods_supported", {"none", "client_secret_post", "client_secret_basic"}},
                                              {"authorization_response_iss_parameter_supported", true},
                                              {"service_documentation", public_url + "/docs"}}
                                             .dump()});
    }

    // RFC 9728: the MCP endpoint and the API are resources of this same server
    Response resource_metadata(const Request &request)
    {
        json scopes = json::array();

        for (std::string_view scope : kScopes)
        {
            scopes.push_back(scope);
        }

        std::string resource = request.path.ends_with("/mcp") ? public_url + "/mcp" : public_url;

        return open_to_programs({.body = json{{"resource", resource},
                                              {"authorization_servers", {public_url}},
                                              {"scopes_supported", scopes},
                                              {"bearer_methods_supported", {"header"}},
                                              {"resource_name", "Ansekai"},
                                              {"resource_documentation", public_url + "/docs"}}
                                             .dump()});
    }

    /**
     * Register a program, RFC 7591
     */
    Response register_client(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!body.is_object())
        {
            return oauth_error(400, "invalid_client_metadata", "The body must be a JSON object");
        }

        std::vector<std::string> redirects;
        auto uris = body.find("redirect_uris");

        if (uris == body.end() || !uris->is_array() || uris->empty() || uris->size() > kMaxRedirects)
        {
            return oauth_error(400, "invalid_redirect_uri", "Between 1 and 10 redirect_uris are needed");
        }

        for (const json &uri : *uris)
        {
            if (!uri.is_string() || !good_redirect(uri.get<std::string>()))
            {
                return oauth_error(400, "invalid_redirect_uri", "A redirect URI must be https, a loopback address or the scheme of an app");
            }

            redirects.push_back(uri.get<std::string>());
        }

        std::string name = text_field(body, "client_name");
        std::string uri = text_field(body, "client_uri");
        std::string logo = text_field(body, "logo_uri");
        std::string method = text_field(body, "token_endpoint_auth_method");

        if (name.empty())
        {
            name = "Unnamed app";
        }

        for (const std::string &address : {uri, logo})
        {
            if (name.size() > kMaxNameSize || (!address.empty() && (!address.starts_with("https://") || address.size() > kMaxUriSize)))
            {
                return oauth_error(400, "invalid_client_metadata", "client_name is at most 100 letters, client_uri and logo_uri are https addresses");
            }
        }

        if (method.empty())
        {
            method = "none";
        }

        if (method != "none" && method != "client_secret_post" && method != "client_secret_basic")
        {
            return oauth_error(400, "invalid_client_metadata", "token_endpoint_auth_method is none, client_secret_post or client_secret_basic");
        }

        for (const char *field : {"grant_types", "response_types"})
        {
            auto list = body.find(field);

            if (list == body.end())
            {
                continue;
            }

            if (!list->is_array())
            {
                return oauth_error(400, "invalid_client_metadata", std::string(field) + " must be a list");
            }

            for (const json &item : *list)
            {
                bool known = item.is_string() && (std::string_view(field) == "grant_types" ? item == "authorization_code" || item == "refresh_token" : item == "code");

                if (!known)
                {
                    return oauth_error(400, "invalid_client_metadata", "Only the authorization code flow with refresh tokens is supported");
                }
            }
        }

        auto &database = ansekai::db::thread_connection();
        std::string id = std::string(kClientPrefix) + ansekai::auth::random_token(16);
        std::string secret = method == "none" ? "" : std::string(kSecretPrefix) + ansekai::auth::random_token(kSecretBytes);

        // Programs that registered and never got a grant go after a month, nothing piles up from those that only tried
        database.query("DELETE FROM oauth_clients c WHERE c.created_at < now() - interval '30 days' AND NOT EXISTS (SELECT 1 FROM oauth_grants g WHERE g.client_id = c.id)");
        database.query("INSERT INTO oauth_clients (id, name, uri, logo_uri, redirect_uris, secret_hash) VALUES ($1, $2, NULLIF($3, ''), NULLIF($4, ''), " ANSEKAI_LIST("$5") ", NULLIF($6, ''))",
                       {id, name, uri, logo, list_text(redirects), secret.empty() ? "" : ansekai::auth::sha256_hex(secret)});

        json answer = {{"client_id", id},
                       {"client_name", name},
                       {"redirect_uris", redirects},
                       {"grant_types", {"authorization_code", "refresh_token"}},
                       {"response_types", {"code"}},
                       {"token_endpoint_auth_method", method},
                       {"client_id_issued_at", std::time(nullptr)}};

        if (!uri.empty())
        {
            answer["client_uri"] = uri;
        }

        if (!logo.empty())
        {
            answer["logo_uri"] = logo;
        }

        if (!secret.empty())
        {
            answer["client_secret"] = secret;
            answer["client_secret_expires_at"] = 0;
        }

        return open_to_programs({.status = 201, .body = answer.dump()});
    }

    /**
     * Start an authorization, the user lands on the consent page
     */
    Response authorize(const Request &request)
    {
        std::string client_id = request.query_value("client_id");
        std::string redirect = request.query_value("redirect_uri");
        auto &database = ansekai::db::thread_connection();
        auto clients = database.query("SELECT to_jsonb(redirect_uris)::text FROM oauth_clients WHERE id = $1", {client_id});

        // Without a known program and one of its own addresses there is nowhere safe to send an error back
        if (clients.empty())
        {
            return consent_error("unknown_client");
        }

        auto redirects = list_of(clients.front()[0]);

        if (redirect.empty() && redirects.size() == 1)
        {
            redirect = redirects.front();
        }

        // Registered isn't enough, the rules of today count for a program that registered under older ones too
        if (std::ranges::find(redirects, redirect) == redirects.end() || !good_redirect(redirect))
        {
            return consent_error("unknown_redirect");
        }

        // A wrong request stays on the consent page with its error: anyone can register a client, sending its user back without a click
        // would make this server a redirect to any address
        std::string state = request.query_value("state");
        auto back = [](std::string_view code) { return consent_error(code); };

        if (request.query_value("response_type") != "code")
        {
            return back("unsupported_response_type");
        }

        std::string challenge = request.query_value("code_challenge");

        // PKCE is not optional here, and only with SHA-256
        if (request.query_value("code_challenge_method") != "S256" || challenge.size() != 43 || state.size() > kMaxStateSize)
        {
            return back("invalid_request");
        }

        auto asked = split_spaces(request.query_value("scope"));
        auto scopes = read_scopes(asked);

        if (!scopes)
        {
            return back("invalid_scope");
        }

        // A program that names no scope asks for everything, the user picks on the consent page
        if (scopes->empty())
        {
            scopes = std::vector<std::string>(kScopes.begin(), kScopes.end());
        }

        auto resource = read_resource(request.query_value("resource"));

        if (!resource)
        {
            return back("invalid_target");
        }

        database.query("DELETE FROM oauth_requests WHERE expires_at < now()");

        auto rows = database.query("INSERT INTO oauth_requests (client_id, redirect_uri, state, challenge, scopes, resource, expires_at) "
                                   "VALUES ($1, $2, $3, $4, " ANSEKAI_LIST("$5") ", $6, now() + $7 * interval '1 minute') RETURNING id",
                                   {client_id, redirect, state, challenge, list_text(*scopes), *resource, std::to_string(kRequestMinutes)});

        return redirect_response(public_url + "/connect?request=" + *rows.front()[0]);
    }

    // The waiting authorization of the consent page, for the user who is signed in there
    std::optional<Row> pending(Database &database, const std::string &id)
    {
        if (!is_uuid(id))
        {
            return std::nullopt;
        }

        auto rows = database.query("SELECT r.client_id, c.name, COALESCE(c.uri, ''), r.redirect_uri, r.state, r.challenge, to_jsonb(r.scopes)::text, r.resource, COALESCE(c.logo_uri, '') "
                                   "FROM oauth_requests r JOIN oauth_clients c ON c.id = r.client_id WHERE r.id = $1 AND r.expires_at > now()",
                                   {id});

        // The browser of the user goes to this address in the end, whatever the answer is
        return rows.empty() || !good_redirect(*rows.front()[3]) ? std::nullopt : std::optional(rows.front());
    }

    // Only a person on the panel decides, never a token
    std::optional<User> panel_user(const Request &request)
    {
        if (!request.header("Authorization").empty())
        {
            return std::nullopt;
        }

        return ansekai::auth::request_user(request);
    }

    Response request_detail(const Request &request)
    {
        auto user = panel_user(request);

        if (!user)
        {
            return error_response(401, "unauthorized");
        }

        auto &database = ansekai::db::thread_connection();
        auto row = pending(database, request.query_value("id"));

        if (!row)
        {
            return error_response(404, "request_not_found");
        }

        std::string redirect = *(*row)[3];
        std::size_t start = redirect.find("://");
        std::string host = start == std::string::npos ? redirect.substr(0, redirect.find(':')) : redirect.substr(start + 3, redirect.find_first_of("/?", start + 3) - start - 3);
        auto granted = database.query("SELECT to_jsonb(scopes)::text, to_jsonb(games)::text FROM oauth_grants WHERE user_id = $1 AND client_id = $2", {user->id, *(*row)[0]});
        json previous = nullptr;

        if (!granted.empty())
        {
            previous = {{"scopes", list_of(granted.front()[0])}, {"games", granted.front()[1] ? json(list_of(granted.front()[1])) : json(nullptr)}};
        }

        return {.body = json{{"client", {{"name", *(*row)[1]}, {"uri", *(*row)[2]}, {"logo", *(*row)[8]}, {"redirectHost", host}}},
                             {"scopes", list_of((*row)[6])},
                             {"games", games_json(database, user->id)},
                             {"previous", previous},
                             {"user", {{"email", user->email}, {"name", user->display_name}}}}
                            .dump()};
    }

    Response approve(const Request &request)
    {
        auto user = panel_user(request);

        if (!user)
        {
            return error_response(401, "unauthorized");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!body.is_object())
        {
            return error_response(400, "invalid_json");
        }

        auto &database = ansekai::db::thread_connection();
        auto row = pending(database, text_field(body, "request"));

        if (!row)
        {
            return error_response(404, "request_not_found");
        }

        // The user may give less than the program asked, never more
        auto offered = list_of((*row)[6]);
        std::vector<std::string> chosen;
        auto scopes = body.find("scopes");

        if (scopes == body.end() || !scopes->is_array())
        {
            return error_response(400, "invalid_scopes");
        }

        for (const json &scope : *scopes)
        {
            if (!scope.is_string() || std::ranges::find(offered, scope.get<std::string>()) == offered.end())
            {
                return error_response(400, "invalid_scopes");
            }

            if (std::ranges::find(chosen, scope.get<std::string>()) == chosen.end())
            {
                chosen.push_back(scope.get<std::string>());
            }
        }

        if (chosen.empty())
        {
            return error_response(400, "invalid_scopes");
        }

        // Every game, or some of the user's own
        std::string games;
        auto picked = body.find("games");

        if (picked != body.end() && picked->is_array())
        {
            std::vector<std::string> ids;

            for (const json &game : *picked)
            {
                if (!game.is_string() || !is_uuid(game.get<std::string>()) ||
                    database.query("SELECT 1 FROM games WHERE id = $1 AND owner_id = $2 AND deleted_at IS NULL", {game.get<std::string>(), user->id}).empty())
                {
                    return error_response(400, "invalid_games");
                }

                ids.push_back(game.get<std::string>());
            }

            if (ids.empty())
            {
                return error_response(400, "invalid_games");
            }

            games = list_text(ids);
        }
        else if (picked == body.end() || !picked->is_string() || *picked != "all")
        {
            return error_response(400, "invalid_games");
        }

        std::string code = ansekai::auth::random_token(kSecretBytes);
        ansekai::db::Transaction transaction(database);

        // The session may have ended since it was read, with a new password for one: what it allows then would outlive it
        if (database.query("SELECT 1 FROM users WHERE id = $1 AND access_epoch = $2 FOR NO KEY UPDATE", {user->id, std::to_string(user->access_epoch)}).empty())
        {
            return error_response(401, "unauthorized");
        }

        auto grant = database.query("INSERT INTO oauth_grants (user_id, client_id, scopes, games) VALUES ($1::uuid, $2, " ANSEKAI_LIST("$3") ", CASE WHEN $4 = '' THEN NULL ELSE " ANSEKAI_LIST("NULLIF($4, '')") "::uuid[] END) "
                                    "ON CONFLICT (user_id, client_id) DO UPDATE SET scopes = EXCLUDED.scopes, games = EXCLUDED.games RETURNING id",
                                    {user->id, *(*row)[0], list_text(chosen), games});

        database.query("INSERT INTO oauth_codes (code_hash, grant_id, redirect_uri, challenge, resource, expires_at) VALUES ($1, $2, $3, $4, $5, now() + $6 * interval '1 second')",
                       {ansekai::auth::sha256_hex(code), *grant.front()[0], *(*row)[3], *(*row)[5], *(*row)[7], std::to_string(kCodeSeconds)});
        database.query("DELETE FROM oauth_requests WHERE id = $1", {text_field(body, "request")});
        database.query("DELETE FROM oauth_codes WHERE expires_at < now() - interval '1 day'");
        database.query("DELETE FROM oauth_tokens WHERE refresh_expires_at < now()");
        transaction.commit();

        return {.body = json{{"redirect", back_to(*(*row)[3], {{"code", code}, {"state", *(*row)[4]}})}}.dump()};
    }

    Response deny(const Request &request)
    {
        auto user = panel_user(request);

        if (!user)
        {
            return error_response(401, "unauthorized");
        }

        json body = ansekai::core::parse_json(request.body);
        auto &database = ansekai::db::thread_connection();
        auto row = body.is_object() ? pending(database, text_field(body, "request")) : std::nullopt;

        if (!row)
        {
            return error_response(404, "request_not_found");
        }

        database.query("DELETE FROM oauth_requests WHERE id = $1", {text_field(body, "request")});

        return {.body = json{{"redirect", back_to(*(*row)[3], {{"error", "access_denied"}, {"state", *(*row)[4]}})}}.dump()};
    }

    // The program that calls the token or revoke endpoint, it proves itself with its secret when it has one
    std::optional<std::string> calling_client(const Request &request, const json &body)
    {
        std::string id = body_value(request, body, "client_id");
        std::string secret = body_value(request, body, "client_secret");
        std::string_view header = request.header("Authorization");

        if (header.starts_with("Basic "))
        {
            std::string pair = base64_decoded(header.substr(6));
            std::size_t colon = pair.find(':');

            if (colon == std::string::npos)
            {
                return std::nullopt;
            }

            id = form_value("v=" + pair.substr(0, colon), "v");
            secret = form_value("v=" + pair.substr(colon + 1), "v");
        }

        auto rows = ansekai::db::thread_connection().query("SELECT COALESCE(secret_hash, '') FROM oauth_clients WHERE id = $1", {id});

        if (rows.empty())
        {
            return std::nullopt;
        }

        const std::string &hash = *rows.front()[0];

        if (!hash.empty() && (secret.empty() || !ansekai::auth::same_text(hash, ansekai::auth::sha256_hex(secret))))
        {
            return std::nullopt;
        }

        return id;
    }

    // Hold the account of a grant until the transaction ends. Tokens are only made and ended with it held: one that is being made never slips past what
    // ends them all, and what a query finds after this is what there is
    void hold_account(Database &database, const std::string &user_id)
    {
        database.query("SELECT 1 FROM users WHERE id = $1 FOR NO KEY UPDATE", {user_id});
    }

    // A refresh token names its line in front of its secret, 32 hex letters nobody else saw. One whose record is long gone still tells which line it was of
    std::string family_of(std::string_view token)
    {
        constexpr std::size_t kFamilySize = 32;

        if (!token.starts_with(kRefreshPrefix) || token.size() != kRefreshPrefix.size() + kFamilySize + kSecretBytes * 2)
        {
            return "";
        }

        std::string family(token.substr(kRefreshPrefix.size(), kFamilySize));

        return family.find_first_not_of("0123456789abcdef") == std::string::npos ? family : "";
    }

    // The account of the refresh token of a program: the one of its record, or of its line when the record is gone
    std::optional<std::string> owner_of(Database &database, const std::string &hash, const std::string &family, const std::string &client)
    {
        auto rows = database.query("SELECT g.user_id FROM oauth_tokens t JOIN oauth_grants g ON g.id = t.grant_id "
                                   "WHERE (t.access_hash = $1 OR t.refresh_hash = $1 OR t.family = NULLIF($2, '')::uuid) AND g.client_id = $3 LIMIT 1",
                                   {hash, family, client});

        return rows.empty() ? std::nullopt : std::optional(*rows.front()[0]);
    }

    // A new access and refresh pair of a grant
    Response issue(Database &database, const std::string &grant, const std::string &family, const std::string &resource)
    {
        std::string access = std::string(kAccessPrefix) + ansekai::auth::random_token(kSecretBytes);
        std::string line = family;

        std::erase(line, '-');

        std::string refresh = std::string(kRefreshPrefix) + line + ansekai::auth::random_token(kSecretBytes);

        database.query("INSERT INTO oauth_tokens (grant_id, family, access_hash, refresh_hash, resource, names_family, access_expires_at, refresh_expires_at) "
                       "VALUES ($1, $2, $3, $4, $5, true, now() + $6 * interval '1 second', now() + $7 * interval '1 day')",
                       {grant, family, ansekai::auth::sha256_hex(access), ansekai::auth::sha256_hex(refresh), resource, std::to_string(kAccessSeconds), std::to_string(kRefreshDays)});

        auto rows = database.query("UPDATE oauth_grants SET last_used_at = now() WHERE id = $1 RETURNING to_jsonb(scopes)::text, client_id", {grant});

        database.query("UPDATE oauth_clients SET last_used_at = now() WHERE id = $1", {*rows.front()[1]});

        return open_to_programs({.body = json{{"access_token", access},
                                              {"token_type", "Bearer"},
                                              {"expires_in", kAccessSeconds},
                                              {"refresh_token", refresh},
                                              {"scope", joined(list_of(rows.front()[0]), ' ')}}
                                             .dump()});
    }

    Response token(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!body.is_object())
        {
            body = nullptr;
        }

        auto client = calling_client(request, body);

        if (!client)
        {
            return oauth_error(401, "invalid_client");
        }

        auto &database = ansekai::db::thread_connection();
        std::string grant_type = body_value(request, body, "grant_type");
        std::string resource_asked = body_value(request, body, "resource");

        if (grant_type == "authorization_code")
        {
            ansekai::db::Transaction transaction(database);
            std::string code_hash = ansekai::auth::sha256_hex(body_value(request, body, "code"));
            auto owner = database.query("SELECT g.user_id FROM oauth_codes c JOIN oauth_grants g ON g.id = c.grant_id WHERE c.code_hash = $1 AND g.client_id = $2", {code_hash, *client});

            if (owner.empty())
            {
                return oauth_error(400, "invalid_grant");
            }

            hold_account(database, *owner.front()[0]);

            auto rows = database.query("SELECT c.grant_id, c.redirect_uri, c.challenge, c.resource, c.family, c.used_at IS NOT NULL, c.expires_at < now() "
                                       "FROM oauth_codes c JOIN oauth_grants g ON g.id = c.grant_id WHERE c.code_hash = $1 AND g.client_id = $2 FOR UPDATE OF c",
                                       {code_hash, *client});

            if (rows.empty())
            {
                return oauth_error(400, "invalid_grant");
            }

            const Row &code = rows.front();

            // A code used twice was taken by someone else, what the first use gave ends too
            if (*code[5] == "t")
            {
                database.query("DELETE FROM oauth_tokens WHERE family = $1", {*code[4]});
                transaction.commit();

                return oauth_error(400, "invalid_grant");
            }

            std::string verifier = body_value(request, body, "code_verifier");

            if (*code[6] == "t" || body_value(request, body, "redirect_uri") != *code[1] || !good_verifier(verifier) ||
                !ansekai::auth::same_text(challenge_of(verifier), *code[2]) || (!resource_asked.empty() && read_resource(resource_asked) != *code[3]))
            {
                return oauth_error(400, "invalid_grant");
            }

            database.query("UPDATE oauth_codes SET used_at = now() WHERE code_hash = $1", {code_hash});

            Response response = issue(database, *code[0], *code[4], *code[3]);

            transaction.commit();

            return response;
        }

        if (grant_type == "refresh_token")
        {
            ansekai::db::Transaction transaction(database);
            std::string token = body_value(request, body, "refresh_token");
            std::string hash = ansekai::auth::sha256_hex(token);
            std::string family = family_of(token);
            auto owner = owner_of(database, hash, family, *client);

            if (!owner)
            {
                return oauth_error(400, "invalid_grant");
            }

            hold_account(database, *owner);

            auto rows = database.query("SELECT t.id, t.grant_id, t.family, t.resource, t.rotated_at IS NOT NULL, t.refresh_expires_at < now() "
                                       "FROM oauth_tokens t JOIN oauth_grants g ON g.id = t.grant_id WHERE t.refresh_hash = $1 AND g.client_id = $2 FOR UPDATE OF t",
                                       {hash, *client});

            // A token of a line that goes on, but none that is known: an old one whose record is gone. It counts like one that came back
            if (rows.empty())
            {
                if (!family.empty())
                {
                    database.query("DELETE FROM oauth_tokens WHERE family = $1::uuid", {family});
                    transaction.commit();
                }

                return oauth_error(400, "invalid_grant");
            }

            const Row &old = rows.front();

            // An old refresh token came back, it was copied: every token of its line ends
            if (*old[4] == "t")
            {
                database.query("DELETE FROM oauth_tokens WHERE family = $1", {*old[2]});
                transaction.commit();

                return oauth_error(400, "invalid_grant");
            }

            if (*old[5] == "t" || (!resource_asked.empty() && read_resource(resource_asked) != *old[3]))
            {
                return oauth_error(400, "invalid_grant");
            }

            // The old pair is done, its access token too
            database.query("UPDATE oauth_tokens SET rotated_at = now(), access_expires_at = LEAST(access_expires_at, now()) WHERE id = $1", {*old[0]});

            // The record of a token that doesn't name its line stays until the token itself runs out, nothing else would tell that it came back
            database.query("DELETE FROM oauth_tokens WHERE family = $1 AND rotated_at < now() - interval '1 day' AND (names_family OR refresh_expires_at < now())", {*old[2]});

            Response response = issue(database, *old[1], *old[2], *old[3]);

            transaction.commit();

            return response;
        }

        return oauth_error(400, "unsupported_grant_type");
    }

    // RFC 7009: the answer is the same whether the token was known or not
    Response revoke(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!body.is_object())
        {
            body = nullptr;
        }

        auto client = calling_client(request, body);

        if (!client)
        {
            return oauth_error(401, "invalid_client");
        }

        std::string token = body_value(request, body, "token");
        std::string hash = ansekai::auth::sha256_hex(token);
        std::string family = family_of(token);
        auto &database = ansekai::db::thread_connection();
        ansekai::db::Transaction transaction(database);

        if (auto owner = owner_of(database, hash, family, *client))
        {
            hold_account(database, *owner);
            database.query("DELETE FROM oauth_tokens t USING oauth_grants g WHERE g.id = t.grant_id AND g.client_id = $2 AND "
                           "(t.family = NULLIF($3, '')::uuid OR t.family IN (SELECT family FROM oauth_tokens WHERE access_hash = $1 OR refresh_hash = $1))",
                           {hash, *client, family});
            transaction.commit();
        }

        return open_to_programs({.body = "{}"});
    }

    /**
     * The programs an account allowed, on its account page
     */
    Response apps(const Request &request)
    {
        auto user = panel_user(request);

        if (!user)
        {
            return error_response(401, "unauthorized");
        }

        auto &database = ansekai::db::thread_connection();
        json list = json::array();

        for (const Row &row : database.query("SELECT c.id, c.name, COALESCE(c.uri, ''), to_jsonb(g.scopes)::text, to_jsonb(g.games)::text, "
                                             "to_char(g.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                                             "to_char(g.last_used_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), COALESCE(c.logo_uri, '') "
                                             "FROM oauth_grants g JOIN oauth_clients c ON c.id = g.client_id WHERE g.user_id = $1 ORDER BY g.created_at DESC",
                                             {user->id}))
        {
            json games = nullptr;

            if (row[4])
            {
                games = json::array();

                for (const std::string &id : list_of(row[4]))
                {
                    auto names = database.query("SELECT name FROM games WHERE id = $1 AND deleted_at IS NULL", {id});

                    if (!names.empty())
                    {
                        games.push_back({{"id", id}, {"name", *names.front()[0]}});
                    }
                }
            }

            list.push_back({{"client", *row[0]},
                            {"name", *row[1]},
                            {"uri", *row[2]},
                            {"logo", *row[7]},
                            {"scopes", list_of(row[3])},
                            {"games", games},
                            {"createdAt", *row[5]},
                            {"lastUsedAt", row[6] ? json(*row[6]) : json(nullptr)}});
        }

        return {.body = json{{"apps", list}}.dump()};
    }

    Response forget_app(const Request &request)
    {
        auto user = panel_user(request);

        if (!user)
        {
            return error_response(401, "unauthorized");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string client = body.is_object() ? text_field(body, "client") : "";
        auto &database = ansekai::db::thread_connection();
        ansekai::db::Transaction transaction(database);

        hold_account(database, user->id);

        auto rows = database.query("DELETE FROM oauth_grants WHERE user_id = $1 AND client_id = $2 RETURNING id", {user->id, client});

        transaction.commit();

        return rows.empty() ? error_response(404, "app_not_found") : Response{.body = "{}"};
    }
} // namespace

/**
 * The access of the bearer token
 */
std::optional<Access> ansekai::oauth::bearer_access(const Request &request)
{
    // Grants live on the main, it signs what reaches a node like it does for the panel
    if (ansekai::site::settings()->role == "node")
    {
        return std::nullopt;
    }

    auto token = bearer_token(request);

    if (!token)
    {
        return std::nullopt;
    }

    auto &database = ansekai::db::thread_connection();
    auto rows = database.query("SELECT g.id, g.user_id, g.client_id, to_jsonb(g.scopes)::text, to_jsonb(g.games)::text, g.last_used_at IS NULL OR g.last_used_at < now() - interval '1 minute' "
                               "FROM oauth_tokens t JOIN oauth_grants g ON g.id = t.grant_id WHERE t.access_hash = $1 AND t.access_expires_at > now()",
                               {ansekai::auth::sha256_hex(*token)});

    if (rows.empty())
    {
        return std::nullopt;
    }

    const Row &row = rows.front();
    auto user = ansekai::auth::find_user(database, *row[1]);

    if (!user || user->hold == "banned")
    {
        return std::nullopt;
    }

    // A program never acts as an admin, the routes it reaches are those of an owner
    user->is_admin = false;

    // Once a minute is enough for the account page to tell a program that is still used
    if (*row[5] == "t")
    {
        database.query("UPDATE oauth_grants SET last_used_at = now() WHERE id = $1", {*row[0]});
    }

    Access access{*user, *row[0], *row[2], list_of(row[3]), std::nullopt};

    if (row[4])
    {
        access.games = list_of(row[4]);
    }

    return access;
}

bool ansekai::oauth::reaches_game(const Access &access, std::string_view game)
{
    return !access.games || std::ranges::find(*access.games, game) != access.games->end();
}

std::vector<ansekai::oauth::TokenRoute> ansekai::oauth::token_routes()
{
    std::vector<TokenRoute> routes;

    for (const Route &route : kRoutes)
    {
        routes.push_back({route.method, route.path, route.scope});
    }

    return routes;
}

std::optional<std::string_view> ansekai::oauth::route_scope(std::string_view method, std::string_view path)
{
    auto route = std::ranges::find_if(kRoutes, [method, path](const Route &item) { return item.method == method && item.path == path; });

    return route == kRoutes.end() ? std::nullopt : std::optional(route->scope);
}

/**
 * The owner of the bearer token for this one request
 */
std::optional<User> ansekai::oauth::oauth_user(const Request &request)
{
    auto route = std::ranges::find_if(kRoutes, [&request](const Route &item) { return item.method == request.method && item.path == request.path; });

    if (route == kRoutes.end() || !bearer_token(request))
    {
        return std::nullopt;
    }

    auto access = bearer_access(request);

    if (!access || std::ranges::find(access->scopes, route->scope) == access->scopes.end())
    {
        return std::nullopt;
    }

    // A grant of some games never lists or makes the others
    if (access->games)
    {
        if (request.path == "/api/games")
        {
            return std::nullopt;
        }

        std::string game = ansekai::network::homes::request_game(request);

        if (!is_uuid(game) || !reaches_game(*access, game))
        {
            return std::nullopt;
        }
    }

    return access->user;
}

const std::string &ansekai::oauth::issuer()
{
    return public_url;
}

void ansekai::oauth::end_all(Database &database, const std::string &user_id)
{
    database.query("DELETE FROM oauth_codes c USING oauth_grants g WHERE g.id = c.grant_id AND g.user_id = $1", {user_id});
    database.query("DELETE FROM oauth_tokens t USING oauth_grants g WHERE g.id = t.grant_id AND g.user_id = $1", {user_id});
}

/**
 * Add the routes of OAuth
 */
void ansekai::oauth::add_routes(Router &router, const core::Config &config)
{
    public_url = config.public_url;

    while (!public_url.empty() && public_url.back() == '/')
    {
        public_url.pop_back();
    }

    for (const char *path : {"/.well-known/oauth-authorization-server", "/.well-known/oauth-protected-resource", "/.well-known/oauth-protected-resource/mcp"})
    {
        router.add("OPTIONS", path, [](const Request &request) { return preflight(request); });
    }

    router.add("GET", "/.well-known/oauth-authorization-server", [](const Request &request) { return server_metadata(request); });
    router.add("GET", "/.well-known/oauth-protected-resource", [](const Request &request) { return resource_metadata(request); });
    router.add("GET", "/.well-known/oauth-protected-resource/mcp", [](const Request &request) { return resource_metadata(request); });

    for (const char *path : {"/oauth/register", "/oauth/token", "/oauth/revoke"})
    {
        router.add("OPTIONS", path, [](const Request &request) { return preflight(request); });
    }

    router.add("POST", "/oauth/register", [](const Request &request) { return register_client(request); }, RouteMode::Blocking);
    router.add("GET", "/oauth/authorize", [](const Request &request) { return authorize(request); }, RouteMode::Blocking);
    router.add("POST", "/oauth/token", [](const Request &request) { return token(request); }, RouteMode::Blocking);
    router.add("POST", "/oauth/revoke", [](const Request &request) { return revoke(request); }, RouteMode::Blocking);

    router.add("GET", "/api/oauth/request", [](const Request &request) { return request_detail(request); }, RouteMode::Blocking);
    router.add("POST", "/api/oauth/approve", [](const Request &request) { return approve(request); }, RouteMode::Blocking);
    router.add("POST", "/api/oauth/deny", [](const Request &request) { return deny(request); }, RouteMode::Blocking);
    router.add("GET", "/api/oauth/apps", [](const Request &request) { return apps(request); }, RouteMode::Blocking);
    router.add("POST", "/api/oauth/apps/revoke", [](const Request &request) { return forget_app(request); }, RouteMode::Blocking);
}
