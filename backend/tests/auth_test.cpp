#include "anteiku/auth/accounts.hpp"
#include "anteiku/auth/crypto.hpp"
#include "anteiku/core/config.hpp"
#include "anteiku/http/request.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using anteiku::auth::hash_password;
using anteiku::auth::normalize_email;
using anteiku::auth::verify_password;
using anteiku::http::Request;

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
    void passwords_verify()
    {
        std::string hash = hash_password("correct horse");

        ANTEIKU_CHECK(hash.starts_with("argon2id$"));
        ANTEIKU_CHECK(!hash.contains("correct"));
        ANTEIKU_CHECK(verify_password("correct horse", hash));
        ANTEIKU_CHECK(!verify_password("correct horsf", hash));
        ANTEIKU_CHECK(!verify_password("", hash));
    }

    void same_password_gets_a_new_salt()
    {
        ANTEIKU_CHECK(hash_password("same password") != hash_password("same password"));
    }

    void broken_hashes_do_not_verify()
    {
        ANTEIKU_CHECK(!verify_password("x", ""));
        ANTEIKU_CHECK(!verify_password("x", "bcrypt$1$2$3$4$5"));
        ANTEIKU_CHECK(!verify_password("x", "argon2id$1"));
        ANTEIKU_CHECK(!verify_password("x", "argon2id$65536$3$1$zz$zz"));
    }

    void tokens_are_unique_hex()
    {
        std::string first = anteiku::auth::random_token(32);

        ANTEIKU_CHECK(first.size() == 64);
        ANTEIKU_CHECK(first != anteiku::auth::random_token(32));
        ANTEIKU_CHECK(anteiku::auth::sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    void emails_are_normalized()
    {
        ANTEIKU_CHECK(normalize_email("Admin@Example.COM") == "admin@example.com");
        ANTEIKU_CHECK(normalize_email("").empty());
        ANTEIKU_CHECK(normalize_email("no-at.example.com").empty());
        ANTEIKU_CHECK(normalize_email("@example.com").empty());
        ANTEIKU_CHECK(normalize_email("a@b").empty());
        ANTEIKU_CHECK(normalize_email("a@b.").empty());
        ANTEIKU_CHECK(normalize_email("a b@c.com").empty());
        ANTEIKU_CHECK(normalize_email("a\r\nb@c.com").empty());
    }

    void cookies_and_queries_are_read()
    {
        Request request;
        std::string header = "theme=dark; anteiku_session=abc; other=1";

        request.headers.emplace_back("Cookie", header);
        request.query = "code=4%2F0A%20b&state=xyz&empty=";

        ANTEIKU_CHECK(request.cookie("anteiku_session") == "abc");
        ANTEIKU_CHECK(request.cookie("session").empty());
        ANTEIKU_CHECK(request.query_value("code") == "4/0A b");
        ANTEIKU_CHECK(request.query_value("state") == "xyz");
        ANTEIKU_CHECK(request.query_value("missing").empty());
    }

    void env_file_is_read()
    {
        const char *path = "anteiku_env_test";
        std::ofstream(path) << "# comment\nANTEIKU_TEST_A=one\n  ANTEIKU_TEST_B = \"two words\"  \nbroken line\nANTEIKU_TEST_C=real\n";

        ::setenv("ANTEIKU_TEST_C", "from process", 1);
        anteiku::core::load_env_file(path);
        std::remove(path);

        ANTEIKU_CHECK(std::string(std::getenv("ANTEIKU_TEST_A")) == "one");
        ANTEIKU_CHECK(std::string(std::getenv("ANTEIKU_TEST_B")) == "two words");
        ANTEIKU_CHECK(std::string(std::getenv("ANTEIKU_TEST_C")) == "from process");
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

    std::puts("ok");
}
