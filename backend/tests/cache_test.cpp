#include "ansekai/cache/cache.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stop_token>
#include <string>
#include <thread>

#include <unistd.h>

using ansekai::cache::Entry;
using ansekai::cache::Key;
using ansekai::cache::Owner;
using ansekai::cache::Result;
using ansekai::cache::Tier;
using ansekai::cache::Write;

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
    constexpr int64_t kBudget = 4 * 1000 * 1000;
    constexpr int64_t kKeyMemory = ansekai::cache::kIndexOverhead + 100; // About what a small key takes in memory

    Owner owner(const std::string &account, int64_t memory = 0)
    {
        Owner owner;

        owner.account = account;
        owner.memory = memory;
        owner.disk = 1 << 30;
        owner.disk_room = 1 << 30;

        return owner;
    }

    bool put(const Owner &owner, const std::string &game, const std::string &player, const std::string &name, Tier tier, std::size_t size = 100)
    {
        Write write;
        Entry entry;

        write.value = "\"" + std::string(size, 'x') + "\"";
        write.tier = tier;

        return ansekai::cache::set(owner, {game, player, name}, write, entry) == Result::Done;
    }

    bool there(const std::string &game, const std::string &player, const std::string &name)
    {
        return ansekai::cache::get({game, player, name}).has_value();
    }

    // The games of an account share its disk, a smaller limit of one takes the keys of that game nobody used for the longest
    void shrinks_one_game()
    {
        Owner one = owner("shrink");

        for (int index = 0; index < 1200; index++)
        {
            ANSEKAI_CHECK(put(one, "big", "", "k" + std::to_string(index), Tier::Disk));
            ANSEKAI_CHECK(put(one, "other", "", "k" + std::to_string(index), Tier::Disk));
        }

        ANSEKAI_CHECK(there("big", "", "k0")); // Used now, it is among the newest

        auto before = ansekai::cache::game_usage("big");
        auto other = ansekai::cache::game_usage("other");

        ansekai::cache::shrink_game("big", before.disk / 2);

        auto after = ansekai::cache::game_usage("big");

        ANSEKAI_CHECK(after.disk <= before.disk / 2 && after.keys >= 590 && after.keys <= 610);
        ANSEKAI_CHECK(there("big", "", "k0") && there("big", "", "k1199") && !there("big", "", "k1") && !there("big", "", "k500"));
        ANSEKAI_CHECK(ansekai::cache::game_usage("other").keys == other.keys && there("other", "", "k1"));

        // Room for the saves of the account comes from its oldest keys, whichever game they are of
        int64_t held = ansekai::cache::disk_bytes("shrink");

        ANSEKAI_CHECK(ansekai::cache::make_room("shrink", 50000));
        ANSEKAI_CHECK(held - ansekai::cache::disk_bytes("shrink") >= 50000 && held - ansekai::cache::disk_bytes("shrink") < 51000);
        ANSEKAI_CHECK(!ansekai::cache::make_room("shrink", held * 2));
        ANSEKAI_CHECK(ansekai::cache::disk_bytes("shrink") == 0 && ansekai::cache::game_usage("big").keys == 0);
    }

    // A key on disk is in memory too, with everything but its value
    void keys_on_disk_take_memory()
    {
        Owner one = owner("index");
        int64_t before = ansekai::cache::node_usage().memory;

        for (int index = 0; index < 100; index++)
        {
            ANSEKAI_CHECK(put(one, "index", "", "k" + std::to_string(index), Tier::Disk, 5000));
        }

        auto usage = ansekai::cache::game_usage("index");

        ANSEKAI_CHECK(usage.disk > 500000 && usage.memory >= 100 * ansekai::cache::kIndexOverhead && usage.memory < 100 * kKeyMemory);
        ANSEKAI_CHECK(ansekai::cache::node_usage().memory - before == usage.memory);
        ansekai::cache::drop_game("index");
        ANSEKAI_CHECK(ansekai::cache::node_usage().memory == before);
    }

    // One player can't push out everyone else
    void a_player_has_its_own_limit()
    {
        Owner one = owner("players");

        for (std::size_t index = 0; index < ansekai::cache::kMaxPlayerKeys + 5; index++)
        {
            ANSEKAI_CHECK(put(one, "players", "alice", "k" + std::to_string(index), Tier::Memory, 1));
        }

        ANSEKAI_CHECK(put(one, "players", "bob", "k0", Tier::Memory) && put(one, "players", "alice", "k7", Tier::Memory));
        ANSEKAI_CHECK(ansekai::cache::game_usage("players").keys == static_cast<int64_t>(ansekai::cache::kMaxPlayerKeys) + 1);
        ANSEKAI_CHECK(!there("players", "alice", "k4") && there("players", "alice", "k5") && there("players", "bob", "k0"));
        ansekai::cache::drop_game("players");
    }

    // A plan that got smaller, or a new limit: what is too much goes and the newest keys stay
    void shrinks_an_account()
    {
        Owner one = owner("smaller");

        for (int index = 0; index < 700; index++)
        {
            ANSEKAI_CHECK(put(one, "smaller", "", "k" + std::to_string(index), Tier::Disk));
        }

        one.disk = 20000;
        ANSEKAI_CHECK(put(one, "smaller", "", "last", Tier::Disk));
        ANSEKAI_CHECK(ansekai::cache::disk_bytes("smaller") <= 20000 && there("smaller", "", "last") && there("smaller", "", "k699") && !there("smaller", "", "k500"));
        ansekai::cache::shrink_account("smaller", 0);
        ANSEKAI_CHECK(ansekai::cache::disk_bytes("smaller") == 0);
    }

    // A plan with a lot of memory and one key in it takes nothing from the others: their parts are whole for as long as what is really used of them fits
    void leaves_what_nobody_uses()
    {
        Owner big = owner("big", kBudget * 50);
        Owner first = owner("first", kBudget / 3);
        Owner second = owner("second", kBudget / 3);

        ANSEKAI_CHECK(put(big, "big", "", "one", Tier::Memory));

        for (int index = 0; index < 9000; index++)
        {
            ANSEKAI_CHECK(put(first, "first", "", "k" + std::to_string(index), Tier::Memory));
        }

        ANSEKAI_CHECK(ansekai::cache::game_usage("first").memory > kBudget / 2); // It borrows what is free

        for (int index = 0; index < 9000; index++)
        {
            ANSEKAI_CHECK(put(second, "second", "", "k" + std::to_string(index), Tier::Memory));
        }

        // The second took back what was borrowed, the part of the first stayed, and so did the key of the big one
        int64_t held = ansekai::cache::game_usage("first").memory;

        ANSEKAI_CHECK(held > kBudget / 3 - kBudget / 20 && held <= kBudget / 3 && there("first", "", "k8999") && there("big", "", "one"));
        ANSEKAI_CHECK(ansekai::cache::keeps_promises() && ansekai::cache::node_usage().memory <= kBudget);

        for (const char *game : {"big", "first", "second"})
        {
            ansekai::cache::drop_game(game);
        }
    }

    // The accounts together use more of their parts than there is: the ones that came first don't leave the others without any
    void shares_what_there_is()
    {
        ANSEKAI_CHECK(ansekai::cache::keeps_promises());

        for (int account = 0; account < 20; account++)
        {
            Owner early = owner("early" + std::to_string(account), kBudget / 10);

            for (int index = 0; index < 400; index++)
            {
                ANSEKAI_CHECK(put(early, "early" + std::to_string(account), "", "k" + std::to_string(index), Tier::Memory));
            }
        }

        Owner late = owner("late", kBudget / 2);

        for (int index = 0; index < 1500; index++)
        {
            ANSEKAI_CHECK(put(late, "late", "", "k" + std::to_string(index), Tier::Memory));
        }

        // Its part is a fifth of all the parts that are used, so it has a fifth of what there is
        int64_t held = ansekai::cache::game_usage("late").memory;

        ANSEKAI_CHECK(held > kBudget / 6 && held < kBudget / 3 && there("late", "", "k1499"));
        ANSEKAI_CHECK(ansekai::cache::game_usage("early3").keys > 100 && ansekai::cache::node_usage().memory <= kBudget);
        ANSEKAI_CHECK(!ansekai::cache::keeps_promises());

        for (int account = 0; account < 20; account++)
        {
            ansekai::cache::drop_game("early" + std::to_string(account));
        }

        ansekai::cache::drop_game("late");
    }

    void drops_games_and_players()
    {
        Owner one = owner("drop");

        for (int index = 0; index < 1200; index++)
        {
            std::string name = "k" + std::to_string(index);

            ANSEKAI_CHECK(put(one, "dropped", index % 3 == 0 ? "" : index % 3 == 1 ? "alice" : "bob", name, index % 2 == 0 ? Tier::Memory : Tier::Disk));
        }

        ANSEKAI_CHECK(put(one, "kept", "alice", "k1", Tier::Memory));
        ansekai::cache::drop_player("dropped", "alice");
        ANSEKAI_CHECK(!there("dropped", "alice", "k1") && !there("dropped", "alice", "k4") && there("dropped", "bob", "k2") && there("dropped", "", "k0"));
        ANSEKAI_CHECK(ansekai::cache::game_usage("dropped").keys == 800 && there("kept", "alice", "k1"));

        // Whoever isn't there has nothing to drop, and a key of the game isn't one of a player
        ansekai::cache::drop_player("dropped", "nobody");
        ansekai::cache::drop_player("dropped", "");
        ANSEKAI_CHECK(ansekai::cache::game_usage("dropped").keys == 800);

        ansekai::cache::drop_game("dropped");
        ANSEKAI_CHECK(ansekai::cache::game_usage("dropped").keys == 0 && !there("dropped", "bob", "k2") && there("kept", "alice", "k1"));
        ansekai::cache::drop_game("kept");
    }

    // The memory is full: an account keeps the part its plan gives it, the oldest key of all the others goes
    void keeps_the_part_of_an_account()
    {
        Owner safe = owner("safe", 100000);
        Owner first = owner("first");
        Owner second = owner("second");

        ANSEKAI_CHECK(put(safe, "safe", "", "old", Tier::Memory));

        for (int index = 0; index < 20000; index++)
        {
            ANSEKAI_CHECK(put(index % 2 == 0 ? first : second, index % 2 == 0 ? "first" : "second", "", "k" + std::to_string(index), Tier::Memory));
        }

        ANSEKAI_CHECK(there("safe", "", "old"));
        ANSEKAI_CHECK(ansekai::cache::node_usage().memory <= kBudget && ansekai::cache::node_usage().memory > kBudget * 9 / 10);
        ANSEKAI_CHECK(!there("first", "", "k0") && !there("second", "", "k1") && there("first", "", "k19998") && there("second", "", "k19999"));

        // Both lost their oldest, neither lost more than the other
        int64_t difference = ansekai::cache::game_usage("first").keys - ansekai::cache::game_usage("second").keys;

        ANSEKAI_CHECK(difference >= -2 && difference <= 2);
    }
} // namespace

int main()
{
    std::string folder = std::filesystem::temp_directory_path() / ("ansekai-cache-test-" + std::to_string(::getpid()));

    std::filesystem::create_directories(folder);
    ansekai::cache::open(folder, kBudget);

    // Objects of many keys are deleted by this thread
    std::jthread keeper([](std::stop_token stop) { ansekai::cache::run(stop); });

    shrinks_one_game();
    keys_on_disk_take_memory();
    a_player_has_its_own_limit();
    shrinks_an_account();
    drops_games_and_players();
    keeps_the_part_of_an_account();
    ansekai::cache::drop_game("safe");
    ansekai::cache::drop_game("first");
    ansekai::cache::drop_game("second");
    leaves_what_nobody_uses();
    shares_what_there_is();

    keeper.request_stop();
    keeper.join();
    std::filesystem::remove_all(folder);
    std::puts("ok");

    return EXIT_SUCCESS;
}
