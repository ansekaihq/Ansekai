#include "ansekai/core/crashes.hpp"
#include "ansekai/plugins/vm.hpp"
#include "ansekai/wire/wire.hpp"
#include "ansekai/worlds/room_world.hpp"
#include "ansekai/worlds/shapes.hpp"
#include "ansekai/worlds/worlds.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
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

    TickResult tick(LoopMachine &machine, std::chrono::milliseconds budget = std::chrono::milliseconds(100))
    {
        Tick tick;

        tick.phase = "tick";
        tick.rate = 10;
        tick.seconds = 0.1;
        tick.budget = budget;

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

    // However the bodies of a world and the parts of a level lie, the trees of Jolt stay inside the arrays it walks them with (cmake/jolt-trees.cmake)
    void trees_stay_shallow()
    {
        for (const char *ratio : {"0.5", "0.6", "0.7", "0.8"})
        {
            auto machine = machine_of(std::string("local ratio = ") + ratio + R"(
                local world = ansekai.physics.world({ maxBodies = 4096 })
                local function row(side)
                    for axis = 1, 3 do
                        local at = 9000 / 1000 ^ (axis - 1)
                        while at > 1e-12 and world:bodyCount() < 2000 do
                            world:addSphere({ position = vector.create(axis == 1 and at * side or 0, axis == 2 and at * side or 0, axis == 3 and at * side or 0), radius = 0.002, motion = "static" })
                            at *= ratio
                        end
                    end
                end
                row(-1)
                world:step(1 / 60)
                row(1)
                ansekai.tick(function()
                    world:step(1 / 60)
                    world:raycast(vector.create(-9500, 0, 0), vector.create(9500, 0, 0))
                    world:castShape({ shape = "sphere", radius = 9000 }, vector.create(5, 5, 5), vector.create(0, 0, 0))
                end)
            )");

            // Under a load the time of the code may end first, what counts is that the server lives
            TickResult result = machine.error().empty() ? tick(machine) : TickResult{};

            if (!machine.error().empty() || (result.outcome != Outcome::Done && result.outcome != Outcome::TimedOut))
            {
                std::fprintf(stderr, "%s %s\n", machine.error().c_str(), result.error.c_str());
                std::abort();
            }
        }

        for (float ratio : {0.6f, 0.7f, 0.8f, 0.9f})
        {
            for (float side : {-1.0f, 1.0f})
            {
                ansekai::worlds::World level;

                for (std::size_t axis = 0; axis < 3; axis++)
                {
                    for (float at = 90000.0f / std::pow(1000.0f, static_cast<float>(axis)); at > 1e-12f && level.bodies.size() < 4000; at *= ratio)
                    {
                        ansekai::worlds::Body part;

                        part.type = ansekai::worlds::ShapeType::Sphere;
                        part.radius = 0.001f;
                        part.position[axis] = at * side;
                        level.bodies.push_back(part);
                    }
                }

                auto built = ansekai::worlds::build(level);

                ANSEKAI_CHECK(built.has_value());

                ansekai::worlds::RoomWorld room(*built);
                ansekai::worlds::CastShape ball;

                ball.kind = ansekai::worlds::CastShape::Kind::Sphere;
                ball.radius = 10;

                // From far out a wide shape meets everything, near the middle it goes through all of the deep part
                for (float from : {95000.0f, 50.0f, 0.5f})
                {
                    ANSEKAI_CHECK(room.cast(ball, {from * side, 0.0001f, 0}, {-from * side, 0, 0.0001f}).has_value());
                    room.raycast({from * side, from, from}, {0, 0, 0});
                }
            }
        }
    }

    // In 2D a body that moves far looks for everything in its way: that ends with the time of the code too, and it still finds a wall when the world has
    // no more pairs to give, for a wall and a platform there are always some
    void fast_bodies_end_in_time_and_hit()
    {
        // Bullets through walls that are close together, and bullets among bullets: without an end these steps take a hundred milliseconds and more
        for (const char *bodies : {R"(for i = 1, 1000 do world:addBox({ position = vector.create(i * 0.05, 0, 0), size = vector.create(0.01, 90, 0), motion = "static" }) end
                                      for i = 1, 3000 do world:addCircle({ position = vector.create(-5 - i * 0.01, i % 40, 0), radius = 0.1, bullet = true, velocity = vector.create(400, 0, 0) }) end)",
                                   R"(for i = 1, 4096 do
                                          local speed = if i % 2 == 0 then 400 else -400
                                          world:addCircle({ position = vector.create(i * 0.0001, 0, 0), radius = 0.1, bullet = true, velocity = vector.create(speed, 0, 0) })
                                      end)"})
        {
            double best = 1;

            // The best of three, a busy machine may hold up any one of them
            for (int turn = 0; turn < 3 && best >= 0.05 * kSlowdown; turn++)
            {
                auto many = machine_of(std::string("local world = ansekai.physics2d.world({ maxBodies = 4096, gravity = vector.create(0, 0, 0) })\n") + bodies +
                                       "\nansekai.tick(function() world:step(0.25) end)");

                ANSEKAI_CHECK(many.error().empty());

                Clock::time_point start = Clock::now();

                tick(many, std::chrono::milliseconds(5));
                best = std::min(best, seconds_since(start));
            }

            ANSEKAI_CHECK(best < 0.05 * kSlowdown);
        }

        auto wall = machine_of(R"(
            local world = ansekai.physics2d.world({ maxBodies = 60, gravity = vector.create(0, 0, 0) })
            for i = 1, 50 do world:addCircle({ position = vector.create(0, 500 + i * 0.001, 0), radius = 1 }) end
            world:addBox({ position = vector.create(50, 0, 0), size = vector.create(0.1, 20, 0), motion = "static" })
            local bullet = world:addCircle({ position = vector.create(0, 0, 0), radius = 0.1, bullet = true, velocity = vector.create(2000, 0, 0) })
            ansekai.tick(function()
                for _ = 1, 20 do world:step(1 / 20) end
                assert(bullet:position().x < 50.2, "the bullet is behind the wall at " .. bullet:position().x)
            end)
        )");

        ANSEKAI_CHECK(wall.error().empty());

        TickResult hit = tick(wall);

        if (hit.outcome != Outcome::Done)
        {
            std::fprintf(stderr, "%s\n", hit.error.c_str());
        }

        ANSEKAI_CHECK(hit.outcome == Outcome::Done);

        // A pile that takes all pairs of its world falls on a floor of tiles and stays there, like a crate far away on its platform
        auto pile = machine_of(R"(
            local world = ansekai.physics2d.world({ maxBodies = 512 })
            local bodies = {}
            for i = 1, 100 do world:addBox({ position = vector.create((i - 50) * 0.25, -1, 0), size = vector.create(0.25, 1, 0), motion = "static" }) end
            for i = 1, 400 do bodies[i] = world:addCircle({ position = vector.create(i * 0.0001, 3 + i * 0.0001, 0), radius = 1 }) end
            world:addBox({ position = vector.create(500, -1, 0), size = vector.create(20, 1, 0), motion = "kinematic" })
            local crate = world:addBox({ position = vector.create(500, 12, 0), size = vector.create(1, 1, 0) })
            ansekai.tick(function()
                for _ = 1, 240 do world:step(1 / 60) end
                local fell = 0
                for _, body in bodies do
                    -- Some roll off at the ends of the floor
                    if body:position().y < -3 and math.abs(body:position().x) < 14 then fell += 1 end
                end
                assert(fell < 10, fell .. " bodies fell through the floor")
                assert(crate:position().y > -0.1, "the crate fell through its platform to " .. crate:position().y)
            end)
        )");

        ANSEKAI_CHECK(pile.error().empty());

        TickResult fell = tick(pile, std::chrono::seconds(20));

        if (fell.outcome != Outcome::Done)
        {
            std::fprintf(stderr, "%s\n", fell.error.c_str());
        }

        ANSEKAI_CHECK(fell.outcome == Outcome::Done);
    }

    // Worlds whose bodies all lie on walls make no more pairs than the machine has memory for
    void pairs_fit_into_the_memory()
    {
        auto full = machine_of(R"(
            local worlds = {}
            for w = 1, 4 do
                worlds[w] = ansekai.physics2d.world({ maxBodies = 2048 })
                for i = 1, 1000 do worlds[w]:addBox({ position = vector.create(i * 0.001, 0, 0), size = vector.create(5, 1, 0), motion = "static" }) end
                for i = 1, 1000 do worlds[w]:addCircle({ position = vector.create(i * 0.001, 0.5, 0), radius = 0.5 }) end
            end
            ansekai.tick(function() for _, world in worlds do world:step(1 / 60) end end)
        )");

        ANSEKAI_CHECK(full.error().empty());
        tick(full, std::chrono::seconds(20));

        // The limit is 16 MB, what the worlds hold without any pair comes on top
        if (full.memory() > 24 * 1024 * 1024)
        {
            std::fprintf(stderr, "the worlds take %zu bytes\n", full.memory());
            std::abort();
        }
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
    trees_stay_shallow();
    fast_bodies_end_in_time_and_hit();
    pairs_fit_into_the_memory();
    a_step_ends_in_time();
    a_full_machine_goes_too();
    a_value_keeps_the_time();

    std::puts("code tests passed");

    return 0;
}
