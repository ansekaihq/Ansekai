#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/config.hpp"
#include "ansekai/http/request.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using ansekai::auth::hash_password;
using ansekai::auth::normalize_email;
using ansekai::auth::verify_password;
using ansekai::http::Request;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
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
    void passwords_verify()
    {
        std::string hash = hash_password("correct horse");

        ANSEKAI_CHECK(hash.starts_with("argon2id$"));
        ANSEKAI_CHECK(!hash.contains("correct"));
        ANSEKAI_CHECK(verify_password("correct horse", hash));
        ANSEKAI_CHECK(!verify_password("correct horsf", hash));
        ANSEKAI_CHECK(!verify_password("", hash));
    }

    void same_password_gets_a_new_salt()
    {
        ANSEKAI_CHECK(hash_password("same password") != hash_password("same password"));
    }

    void broken_hashes_do_not_verify()
    {
        ANSEKAI_CHECK(!verify_password("x", ""));
        ANSEKAI_CHECK(!verify_password("x", "bcrypt$1$2$3$4$5"));
        ANSEKAI_CHECK(!verify_password("x", "argon2id$1"));
        ANSEKAI_CHECK(!verify_password("x", "argon2id$65536$3$1$zz$zz"));
    }

    void tokens_are_unique_hex()
    {
        std::string first = ansekai::auth::random_token(32);

        ANSEKAI_CHECK(first.size() == 64);
        ANSEKAI_CHECK(first != ansekai::auth::random_token(32));
        ANSEKAI_CHECK(ansekai::auth::sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    void emails_are_normalized()
    {
        ANSEKAI_CHECK(normalize_email("Admin@Example.COM") == "admin@example.com");
        ANSEKAI_CHECK(normalize_email("").empty());
        ANSEKAI_CHECK(normalize_email("no-at.example.com").empty());
        ANSEKAI_CHECK(normalize_email("@example.com").empty());
        ANSEKAI_CHECK(normalize_email("a@b").empty());
        ANSEKAI_CHECK(normalize_email("a@b.").empty());
        ANSEKAI_CHECK(normalize_email("a b@c.com").empty());
        ANSEKAI_CHECK(normalize_email("a\r\nb@c.com").empty());
    }

    void cookies_and_queries_are_read()
    {
        Request request;
        std::string header = "theme=dark; ansekai_session=abc; other=1";

        request.headers.emplace_back("Cookie", header);
        request.query = "code=4%2F0A%20b&state=xyz&empty=";

        ANSEKAI_CHECK(request.cookie("ansekai_session") == "abc");
        ANSEKAI_CHECK(request.cookie("session").empty());
        ANSEKAI_CHECK(request.query_value("code") == "4/0A b");
        ANSEKAI_CHECK(request.query_value("state") == "xyz");
        ANSEKAI_CHECK(request.query_value("missing").empty());
    }

    void env_file_is_read()
    {
        const char *path = "ansekai_env_test";
        std::ofstream(path) << "# comment\nANSEKAI_TEST_A=one\n  ANSEKAI_TEST_B = \"two words\"  \nbroken line\nANSEKAI_TEST_C=real\n";

        ::setenv("ANSEKAI_TEST_C", "from process", 1);
        ansekai::core::load_env_file(path);
        std::remove(path);

        ANSEKAI_CHECK(std::string(std::getenv("ANSEKAI_TEST_A")) == "one");
        ANSEKAI_CHECK(std::string(std::getenv("ANSEKAI_TEST_B")) == "two words");
        ANSEKAI_CHECK(std::string(std::getenv("ANSEKAI_TEST_C")) == "from process");
    }

    void secrets_lock_and_open()
    {
        std::string key = ansekai::auth::random_token(32);
        std::string locked = ansekai::auth::encrypt_text(key, "ticket private key");

        ANSEKAI_CHECK(locked.find("ticket") == std::string::npos);
        ANSEKAI_CHECK(ansekai::auth::decrypt_text(key, locked) == "ticket private key");
        // A fresh nonce each time
        ANSEKAI_CHECK(ansekai::auth::encrypt_text(key, "ticket private key") != locked);
        // Another key, a changed text and a short text open nothing
        ANSEKAI_CHECK(!ansekai::auth::decrypt_text(ansekai::auth::random_token(32), locked));
        std::string changed = locked;
        changed[30] = changed[30] == 'a' ? 'b' : 'a';
        ANSEKAI_CHECK(!ansekai::auth::decrypt_text(key, changed));
        ANSEKAI_CHECK(!ansekai::auth::decrypt_text(key, "abcd"));
        ANSEKAI_CHECK(ansekai::auth::decrypt_text(key, ansekai::auth::encrypt_text(key, "")) == "");
    }
} // namespace

int main()
{
    passwords_verify();
    same_password_gets_a_new_salt();
    broken_hashes_do_not_verify();
    tokens_are_unique_hex();
    emails_are_normalized();
    cookies_and_queries_are_read();
    env_file_is_read();
    secrets_lock_and_open();

    std::puts("ok");
}
