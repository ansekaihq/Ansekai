#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace ansekai::players
{
    // Raw bytes, secret signs HS256 and the pair signs EdDSA and PASETO
    struct TokenKeys
    {
        std::string secret;
        std::string private_key;
        std::string public_key;
    };

    // What a token says
    struct TokenClaims
    {
        std::string game_id;
        std::string player_id;
        std::string session_id;
        int64_t issued_at; // Unix seconds
        int64_t expires_at; // Zero means that the token never ends
    };

    enum class TokenCheck
    {
        Valid,
        Invalid, // Not made by this game
        Expired  // Made by this game, its time is over
    };

    // Make the keys of a game
    TokenKeys make_token_keys();

    // Is the text a token type
    bool known_token_type(std::string_view type);

    // Make a signed token, type is jwt_hs256, jwt_eddsa or paseto_v4_public
    std::string issue_token(std::string_view type, const TokenKeys &keys, const TokenClaims &claims);

    // Does the text look like a signed token, an opaque token has no parts
    bool signed_token(std::string_view token);

    // Check a signed token of any type, old tokens stay valid when the setting of a game changes
    TokenCheck check_token(std::string_view token, const TokenKeys &keys, std::string_view game_id, int64_t now);
} // namespace ansekai::players
