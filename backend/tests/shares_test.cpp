#include "ansekai/core/allowance.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/plugins/code_cache.hpp"
#include "ansekai/plugins/vm.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

using ansekai::core::Allowance;
using ansekai::plugins::CodeCache;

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
    // Who took its second waits until it is paid back, the others don't
    void a_second_of_threads()
    {
        Allowance allowance;
        auto now = Allowance::Clock::now();

        ANSEKAI_CHECK(allowance.left("busy", 1000, false, now) && allowance.left("quiet", 1000, false, now));
        allowance.spend("busy", 1500);
        ANSEKAI_CHECK(!allowance.left("busy", 1000, false, now));
        ANSEKAI_CHECK(allowance.left("quiet", 1000, false, now));
        // One of the same key that had no turn for long still gets one
        ANSEKAI_CHECK(allowance.left("busy", 1000, true, now));
        allowance.spend("busy", 500);
        ANSEKAI_CHECK(!allowance.left("busy", 1000, true, now));
        allowance.spend("busy", -500);
        ANSEKAI_CHECK(!allowance.left("busy", 1000, false, now + std::chrono::milliseconds(400)));
        ANSEKAI_CHECK(allowance.left("busy", 1000, false, now + std::chrono::milliseconds(600)));

        // One step that took very long is paid back in a few seconds
        allowance.spend("busy", 1000000);
        now += std::chrono::seconds(1);
        ANSEKAI_CHECK(!allowance.left("busy", 1000, false, now));
        ANSEKAI_CHECK(!allowance.left("busy", 1000, false, now + std::chrono::milliseconds(1900)));
        ANSEKAI_CHECK(allowance.left("busy", 1000, false, now + std::chrono::milliseconds(2100)));

        // One that is forgotten starts again with nothing taken
        allowance.spend("busy", 1000000);
        ANSEKAI_CHECK(allowance.left("quiet", 1000, false, now + std::chrono::minutes(3)));
        ANSEKAI_CHECK(allowance.left("busy", 1000, false, now + std::chrono::minutes(3)));
    }

    // The code that waited longest goes, and code that runs stays with who runs it
    void code_by_its_bytes()
    {
        CodeCache cache(9000);
        auto code = [](std::size_t size) { return std::make_shared<const std::string>(size, 'x'); };

        cache.keep("one", code(3000));
        cache.keep("two", code(3000));

        auto running = cache.find("two");

        ANSEKAI_CHECK(cache.find("one") != nullptr);
        cache.keep("three", code(3000));
        ANSEKAI_CHECK(cache.find("one") != nullptr && cache.find("three") != nullptr && cache.bytes() <= 9000);
        ANSEKAI_CHECK(cache.find("two") == nullptr && running->size() == 3000);

        // Code bigger than all of it isn't kept, and the same key twice counts once
        cache.keep("huge", code(20000));
        ANSEKAI_CHECK(cache.find("huge") == nullptr && cache.find("one") != nullptr);

        std::size_t before = cache.bytes();

        cache.keep("one", code(3000));
        ANSEKAI_CHECK(cache.bytes() == before);
    }

    // The source is only asked for when the code isn't there, and code that doesn't compile is nobody's
    void compiled_once()
    {
        int asked = 0;
        auto source = [&asked] { asked++; return std::optional<std::string>("return 1"); };
        auto first = ansekai::plugins::compiled("test 1", source);

        ANSEKAI_CHECK(first != nullptr && ansekai::plugins::compiled("test 1", source) == first && asked == 1);
        ANSEKAI_CHECK(ansekai::plugins::compiled("test 2", [] { return std::nullopt; }) == nullptr);
        ANSEKAI_CHECK(ansekai::plugins::compiled("test 3", [] { return std::optional<std::string>("return return"); }) == nullptr);
    }

    // A plugin offers so many names, one more ends its top
    void names_of_a_plugin()
    {
        auto offered = [](int count)
        {
            auto code = ansekai::plugins::compile("local f = function() end for i = 1, " + std::to_string(count) + " do ansekai.rpc(\"r\" .. i, f) end");

            return ansekai::plugins::inspect("many", code.bytecode, "game", "");
        };

        ANSEKAI_CHECK(offered(256).error.empty() && offered(256).handlers.size() == 256);
        ANSEKAI_CHECK(offered(257).error.contains("at most 256 rpcs"));
        ANSEKAI_CHECK(offered(60000).error.contains("at most 256 rpcs"));

        // One that was published with more before the limit still runs
        ansekai::players::GameAccess access;
        std::string name = "many";
        auto code = ansekai::plugins::compile("for i = 1, 300 do ansekai.rpc(\"r\" .. i, function() return i end) end");
        auto result = ansekai::plugins::run({access, name, code.bytecode, "rpc", "r299", {}, std::nullopt});

        ANSEKAI_CHECK(result.outcome == ansekai::plugins::Outcome::Done && result.value == 299);
    }

    // A text that is no id becomes the one no row has, it never stops a statement
    void ids()
    {
        ANSEKAI_CHECK(ansekai::db::id("0e37df36-f698-11e6-8dd4-cb9ced3df976") == "0e37df36-f698-11e6-8dd4-cb9ced3df976");
        ANSEKAI_CHECK(ansekai::db::id("0E37DF36-F698-11E6-8DD4-CB9CED3DF976") == "0e37df36-f698-11e6-8dd4-cb9ced3df976");

        for (const char *text : {"", "nobody", "0e37df36-f698-11e6-8dd4-cb9ced3df97g", "0e37df36xf698-11e6-8dd4-cb9ced3df976", "0e37df36-f698-11e6-8dd4-cb9ced3df9766"})
        {
            ANSEKAI_CHECK(ansekai::db::id(text) == "00000000-0000-0000-0000-000000000000");
        }
    }
} // namespace

int main()
{
    a_second_of_threads();
    code_by_its_bytes();
    compiled_once();
    names_of_a_plugin();
    ids();

    std::puts("shares tests passed");
}
