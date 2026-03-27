#include "anteiku/players/tokens.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using anteiku::players::check_token;
using anteiku::players::issue_token;
using anteiku::players::make_token_keys;
using anteiku::players::TokenCheck;
using anteiku::players::TokenClaims;

// Stop the test if the condition is false, it also works in release builds
#define ANTEIKU_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    const TokenClaims kClaims{"game", "player", "session", 1000, 2000};

    void every_type_expires_on_time()
    {
        auto keys = make_token_keys();

        for (const char *type : {"jwt_hs256", "jwt_eddsa", "paseto_v4_public"})
        {
            std::string token = issue_token(type, keys, kClaims);

            ANTEIKU_CHECK(check_token(token, keys, "game", 1999) == TokenCheck::Valid);
            ANTEIKU_CHECK(check_token(token, keys, "game", 2000) == TokenCheck::Expired);
            ANTEIKU_CHECK(check_token(token, keys, "game", 9999) == TokenCheck::Expired);
        }
    }

    void zero_never_ends()
    {
        auto keys = make_token_keys();

        for (const char *type : {"jwt_hs256", "jwt_eddsa", "paseto_v4_public"})
        {
            std::string token = issue_token(type, keys, {"game", "player", "session", 1000, 0});

            ANTEIKU_CHECK(check_token(token, keys, "game", 4000000000) == TokenCheck::Valid);
            ANTEIKU_CHECK(check_token(token, keys, "other game", 1500) == TokenCheck::Invalid);

            std::string changed = token;

            changed[changed.size() / 2] = changed[changed.size() / 2] == 'A' ? 'B' : 'A';

            ANTEIKU_CHECK(check_token(changed, keys, "game", 1500) == TokenCheck::Invalid);
        }
    }

    void other_games_and_changed_tokens_fail()
    {
        auto keys = make_token_keys();
        auto others = make_token_keys();

        for (const char *type : {"jwt_hs256", "jwt_eddsa", "paseto_v4_public"})
        {
            std::string token = issue_token(type, keys, kClaims);

            ANTEIKU_CHECK(check_token(token, keys, "other game", 1500) == TokenCheck::Invalid);
            ANTEIKU_CHECK(check_token(token, others, "game", 1500) == TokenCheck::Invalid);

            for (std::size_t index = 0; index < token.size(); index += 7)
            {
                std::string changed = token;

                changed[index] = changed[index] == 'A' ? 'B' : 'A';

                ANTEIKU_CHECK(check_token(changed, keys, "game", 1500) != TokenCheck::Valid);
            }
        }
    }

    // An expired token that someone edits must not look expired, that would confirm the guess
    void a_forged_old_token_is_invalid()
    {
        auto keys = make_token_keys();
        auto others = make_token_keys();

        ANTEIKU_CHECK(check_token(issue_token("jwt_hs256", others, kClaims), keys, "game", 9999) == TokenCheck::Invalid);
    }

    void no_algorithm_tricks()
    {
        auto keys = make_token_keys();
        std::string token = issue_token("jwt_eddsa", keys, kClaims);
        std::string body = token.substr(token.find('.'));

        // {"alg":"none","typ":"JWT"}
        ANTEIKU_CHECK(check_token("eyJhbGciOiJub25lIiwidHlwIjoiSldUIn0" + body, keys, "game", 1500) == TokenCheck::Invalid);
        ANTEIKU_CHECK(check_token("a.b", keys, "game", 1500) == TokenCheck::Invalid);
        ANTEIKU_CHECK(check_token("a.b.c.d", keys, "game", 1500) == TokenCheck::Invalid);
        ANTEIKU_CHECK(check_token("v4.public.", keys, "game", 1500) == TokenCheck::Invalid);
        ANTEIKU_CHECK(check_token("...", keys, "game", 1500) == TokenCheck::Invalid);
    }
} // namespace

int main()
{
    every_type_expires_on_time();
    zero_never_ends();
    other_games_and_changed_tokens_fail();
    a_forged_old_token_is_invalid();
    no_algorithm_tricks();
}
