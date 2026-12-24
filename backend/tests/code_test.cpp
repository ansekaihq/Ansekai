#include "ansekai/core/crashes.hpp"
#include "ansekai/plugins/vm.hpp"
#include "ansekai/wire/wire.hpp"
#include "ansekai/worlds/room_world.hpp"
#include "ansekai/worlds/shapes.hpp"
#include "ansekai/worlds/worlds.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include <malloc.h>
#include <unistd.h>

using ansekai::plugins::LoopMachine;
using ansekai::plugins::Outcome;
using ansekai::plugins::Tick;
using ansekai::plugins::TickResult;
using Clock = std::chrono::steady_clock;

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

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr int kSlowdown = 10;
#else
constexpr int kSlowdown = 1;
#endif

namespace
{
    double seconds_since(Clock::time_point start)
    {
        return std::chrono::duration<double>(Clock::now() - start).count();
    }

    LoopMachine machine_of(const std::string &source)
    {
        auto compiled = ansekai::plugins::compile(source);

        ANSEKAI_CHECK(compiled.error.empty());

        return LoopMachine({}, "test", compiled.bytecode);
    }

    TickResult tick(LoopMachine &machine)
    {
        Tick tick;

        tick.phase = "tick";
        tick.rate = 10;
        tick.seconds = 0.1;
        tick.budget = std::chrono::milliseconds(100);

        return machine.step(tick);
    }

    // Functions of the library with long loops of their own end with the time of the code, each of these took from seconds to minutes
    void the_library_keeps_the_time()
    {
        const char *kSlow[] = {
            R"luau(string.find(string.rep("a", 60000), "[" .. string.rep("b", 60000) .. "a]*"))luau",
            R"luau(string.gsub(string.rep("a", 60000), ".-[" .. string.rep("b", 60000) .. "]", ""))luau",
            R"luau(string.match(string.rep("a", 60000), "[" .. string.rep("b", 60000) .. "a]+$"))luau",
            R"luau(string.find(string.rep("a", 400000), string.rep("a", 200000) .. "b", 1, true))luau",
            R"luau(string.split(string.rep("a", 400000), string.rep("a", 100000) .. "b" .. string.rep("a", 100000)))luau",
            R"luau(local a = string.rep("a", 2000000)
               local b, c, t = a .. "b", a .. "c", {}
               for i = 1, 50000 do t[i] = if i % 2 == 0 then b else c end
               table.sort(t))luau",
        };

        for (const char *code : kSlow)
        {
            auto machine = machine_of(std::string("ansekai.tick(function() ") + code + " end)");
            Clock::time_point start = Clock::now();

            ANSEKAI_CHECK(machine.error().empty());
            ANSEKAI_CHECK(tick(machine).outcome == Outcome::TimedOut);
            ANSEKAI_CHECK(seconds_since(start) < 1.5 * kSlowdown);
        }
    }

    // And what they find stays the same
    void the_library_finds_the_same()
    {
        auto machine = machine_of(R"luau(
            assert(string.find("hello world", "o w", 1, true) == 5)
            assert(string.find(string.rep("ab", 5000) .. "c", "bc", 1, true) == 10000)
            assert(string.find("aaa", "aaaa", 1, true) == nil and string.find("abc", "", 1, true) == 1)
            assert(string.match(string.rep("x", 70000) .. "7", "x*(%d)") == "7")
            assert(#string.match(string.rep("ab", 40000), "[ab]*") == 80000)
            assert(table.concat(string.split("a,b,,c", ","), "|") == "a|b||c")
            assert(#string.split(string.rep("a--", 30000), "--") == 30001 and #string.split("abc", "") == 3)
            local t = {}
            for i = 1, 5000 do t[i] = (i * 7919) % 5003 end
            table.sort(t)
            for i = 2, #t do assert(t[i - 1] <= t[i]) end
            table.sort(t, function(a, b) return a > b end)
            assert(t[1] > t[#t])
            ansekai.tick(function() end)
        )luau");

        ANSEKAI_CHECK(machine.error().empty());
    }

    // Bodies that come and go without a step: the tree of the world is built again in time, whatever its size and its layers
    void bodies_come_and_go()
    {
        for (const char *world : {"{}", "{ maxBodies = 8 }", "{ maxBodies = 4096 }"})
        {
            auto machine = machine_of(std::string("local world = ansekai.physics.world(") + world + R"()
                local ring, made = {}, 0
                local size = if world:bodyCount() == 0 then 7 else 0
                ansekai.tick(function()
                    for _ = 1, 10000 do
                        made += 1
                        local slot = made % size + 1
                        if ring[slot] then ring[slot]:remove() end
                        ring[slot] = world:addSphere({ position = vector.create(made % 50, 0, 0), motion = if made % 3 == 0 then "static" else "dynamic" })
                    end
                    if made == 30000 then world:step(1 / 60) assert(world:bodyCount() == 7) end
                end)
            )");

            ANSEKAI_CHECK(machine.error().empty());

            for (int step = 0; step < 3; step++)
            {
                Outcome outcome = tick(machine).outcome;

                ANSEKAI_CHECK(outcome == Outcome::Done || outcome == Outcome::TimedOut);
            }
        }

        // The limit of a world is the one it was made with, and a search finds each of many bodies that joined one by one
        auto machine = machine_of(R"(
            local small = ansekai.physics.world({ maxBodies = 10 })
            for _ = 1, 10 do small:addSphere({}) end
            assert(not pcall(function() small:addSphere({}) end) and small:bodyCount() == 10)
            local wide = ansekai.physics.world({ maxBodies = 1500 })
            for i = 1, 1500 do wide:addBox({ position = vector.create(i * 3, 0, 0), motion = "static" }) end
            for i = 1, 1500 do assert(wide:raycast(vector.create(i * 3, 5, 0), vector.create(i * 3, -5, 0)), i) end
            ansekai.tick(function() end)
        )");

        ANSEKAI_CHECK(machine.error().empty());
    }

    // Thousands of bodies in one place all touch each other, the step ends with the time of the code
    void a_step_ends_in_time()
    {
        auto machine = machine_of(R"(
            local world = ansekai.physics.world({ maxBodies = 4096 })
            for i = 1, 4096 do world:addSphere({ position = vector.create((i % 7) * 0.01, 0, 0) }) end
            ansekai.tick(function() world:step(0.25) end)
        )");
        Clock::time_point start = Clock::now();

        ANSEKAI_CHECK(machine.error().empty() && tick(machine).outcome == Outcome::TimedOut);
        ANSEKAI_CHECK(seconds_since(start) < 1.5 * kSlowdown);

        // The same in 2D, where a world that has its pairs looks for no more
        auto flat = machine_of(R"(
            local world = ansekai.physics2d.world({ maxBodies = 4096 })
            for i = 1, 4096 do world:addCircle({ position = vector.create((i % 7) * 0.01, 0, 0) }) end
            ansekai.tick(function() for _ = 1, 3 do world:step(0.25) end end)
        )");

        start = Clock::now();
        tick(flat);
        ANSEKAI_CHECK(flat.error().empty() && seconds_since(start) < 0.5 * kSlowdown);

        // The world of a room: a level of many shapes in one place and objects in the middle of them
        ansekai::worlds::World level;

        for (int index = 0; index < 12000; index++)
        {
            ansekai::worlds::Body box;

            box.half_extents = {5, 5, 5};
            box.position = {static_cast<float>(index) * 1e-5f, 0, 0};
            level.bodies.push_back(box);
        }

        for (int index = 0; index < 256; index++)
        {
            ansekai::worlds::WorldObject object;

            object.key = "o" + std::to_string(index);
            object.body.type = ansekai::worlds::ShapeType::Sphere;
            object.body.radius = 1;
            object.body.position = {static_cast<float>(index) * 0.001f, 0, 0};
            level.objects.push_back(object);
        }

        auto built = ansekai::worlds::build(level);

        ANSEKAI_CHECK(built.has_value());

        ansekai::worlds::RoomWorld room(*built);

        start = Clock::now();
        room.step(0.05);
        ANSEKAI_CHECK(room.late() && seconds_since(start) < 1.5 * kSlowdown);

        // One with room between its shapes isn't late
        level.bodies.resize(1);
        level.objects.resize(1);
        level.objects[0].body.position = {0, 8, 0};

        ansekai::worlds::RoomWorld calm(*ansekai::worlds::build(level));

        for (int step = 0; step < 120; step++)
        {
            calm.step(1.0 / 60);
            ANSEKAI_CHECK(!calm.late());
        }

        ANSEKAI_CHECK(std::abs(calm.state(0).position[1] - 6) < 0.1f);
    }

    std::size_t resident()
    {
        std::ifstream in("/proc/self/statm");
        std::size_t all = 0;
        std::size_t mine = 0;

        in >> all >> mine;

        return mine * static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    }

    // Code that fills its memory to the last byte and throws a number: the error is told, and the machine goes with everything it held
    void a_full_machine_goes_too()
    {
        auto compiled = ansekai::plugins::compile(R"luau(
            local t, n = table.create(300000), 0
            local function fill(make) pcall(function() while true do n += 1 t[n] = make(n) end end) end
            fill(function() return buffer.create(100000) end)
            fill(function() return buffer.create(1000) end)
            fill(function(i) return "x" .. i end)
            fill(function(i) return string.format("%d.%d", i, i % 7) end)
            error(987.125, 0)
        )luau");

        for (int load = 0; load < 3; load++)
        {
            LoopMachine machine({}, "test", compiled.bytecode);

            ANSEKAI_CHECK(machine.error() == "987.125" || machine.error() == "the top of the code ran out of time");
        }

        malloc_trim(0);

        std::size_t before = resident();

        for (int load = 0; load < 20; load++)
        {
            LoopMachine machine({}, "test", compiled.bytecode);
        }

        malloc_trim(0);
        ANSEKAI_CHECK(kSlowdown > 1 || resident() < before + 40 * 1000 * 1000);

        // An error is told up to a size, never half a letter of it, and any other value says that much
        ANSEKAI_CHECK(machine_of(R"luau(error(string.rep("ü", 100000), 0))luau").error().size() == 2000);
        ANSEKAI_CHECK(machine_of("error({}, 0)").error() == "the code failed" && machine_of("error(nil, 0)").error() == "the code failed");

        // An empty one is an error too, and code whose top failed has nothing to run
        for (const char *source : {R"(ansekai.tick(function() end) error("", 0))", R"(ansekai.tick(function() end) error(string.rep("\128", 3000), 0))"})
        {
            auto failed = machine_of(source);

            ANSEKAI_CHECK(!failed.error().empty() && ansekai::wire::utf8(failed.error()));
            ANSEKAI_CHECK(tick(failed).outcome == Outcome::Crashed);
        }

        auto broken = machine_of(R"(ansekai.tick(function() print("\255 is no text") error("\255\254 broken", 0) end))");
        TickResult said = tick(broken);

        ANSEKAI_CHECK(said.outcome == Outcome::Crashed && said.error.ends_with(" broken") && ansekai::wire::utf8(said.error) && ansekai::wire::utf8(said.logs.at(0)));
    }

    // A table that was big once takes long to walk, a value that has it thousands of times still ends with the time of the code
    void a_value_keeps_the_time()
    {
        auto compiled = ansekai::plugins::compile(R"(
            local shell = {}
            for i = 1, 60000 do shell["k" .. i] = 1 end
            for i = 1, 60000 do shell["k" .. i] = nil end
            ansekai.rpc("walk", function() return table.create(8000, shell) end)
        )");
        Clock::time_point start = Clock::now();
        auto result = ansekai::plugins::run({{}, "test", compiled.bytecode, "rpc", "walk", {}, std::nullopt});

        ANSEKAI_CHECK(result.outcome == Outcome::TimedOut && seconds_since(start) < 1.0 * kSlowdown);
    }
} // namespace

int main()
{
    the_library_keeps_the_time();
    the_library_finds_the_same();
    bodies_come_and_go();
    a_step_ends_in_time();
    a_full_machine_goes_too();
    a_value_keeps_the_time();

    std::puts("code tests passed");

    return 0;
}
