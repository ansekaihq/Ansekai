#pragma once

#include "ansekai/auth/accounts.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// OAuth 2.1 for every program that acts for an account: the AI assistants of the MCP server first, any later integration the same way
// A program registers itself, sends its user to the consent page and trades the code for tokens with PKCE
// Its access token reaches only the routes of the scopes the user allowed, and only the games the user chose
namespace ansekai::oauth
{
    // What a valid access token may do
    struct Access
    {
        auth::User user;
        std::string grant;
        std::string client;
        std::vector<std::string> scopes;
        std::optional<std::vector<std::string>> games; // Empty means every game of the account
    };

    // The access of the token in the Authorization header, empty when it holds none or one that ended
    std::optional<Access> bearer_access(const http::Request &request);

    // Can the access reach this game
    bool reaches_game(const Access &access, std::string_view game);

    // The scope a route of the panel needs, empty when no token ever reaches it
    std::optional<std::string_view> route_scope(std::string_view method, std::string_view path);

    // A route a token can reach and the scope it needs
    struct TokenRoute
    {
        std::string_view method;
        std::string_view path;
        std::string_view scope;
    };

    // Every route a token can reach, an assistant reads them to know what it can call
    std::vector<TokenRoute> token_routes();

    // The owner of the token in the Authorization header, when this request is one its scopes and games allow
    std::optional<auth::User> oauth_user(const http::Request &request);

    // The address of this server as programs see it, the issuer of its tokens
    const std::string &issuer();

    // Every token of the account ends, and every code that waits to become one, like when its password changes. The caller holds the row of the account
    void end_all(db::Database &database, const std::string &user_id);

    // The routes of /oauth, /.well-known and /api/oauth
    void add_routes(http::Router &router, const core::Config &config);
} // namespace ansekai::oauth
