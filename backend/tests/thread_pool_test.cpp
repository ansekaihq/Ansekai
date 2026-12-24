#include "ansekai/core/thread_pool.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using ansekai::core::Lane;
using ansekai::core::ThreadPool;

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
    // One thread held by a first job: the jobs behind it run a lane at a time in turn, not in the order they came
    void lanes_take_turns()
    {
        std::promise<void> open;
        std::shared_future<void> gate = open.get_future().share();
        std::promise<void> started;
        std::mutex mutex;
        std::vector<std::string> order;
        std::promise<void> finished;

        {
            ThreadPool pool(1, 16);
            auto record = [&](std::string name, bool last = false)
            {
                return [&, name, last]
                {
                    std::scoped_lock lock(mutex);
                    order.push_back(name);

                    if (last)
                    {
                        finished.set_value();
                    }
                };
            };

            ANSEKAI_CHECK(pool.submit("flood", [&] { started.set_value(); gate.wait(); }));
            started.get_future().wait();
            ANSEKAI_CHECK(pool.submit("flood", record("flood 1")));
            ANSEKAI_CHECK(pool.submit("flood", record("flood 2")));
            ANSEKAI_CHECK(pool.submit("flood", record("flood 3")));
            ANSEKAI_CHECK(pool.submit("quiet", record("quiet")));
            ANSEKAI_CHECK(pool.submit("other", record("other", true)));
            open.set_value();
            finished.get_future().wait();
        }

        // The flood had three jobs waiting first, the others each wait for one of them at most
        ANSEKAI_CHECK((order == std::vector<std::string>{"flood 1", "quiet", "other", "flood 2", "flood 3"}));
    }

    // A lane takes at most its share of the queue, the other lanes still find room
    void lane_limit()
    {
        std::promise<void> open;
        std::shared_future<void> gate = open.get_future().share();
        std::promise<void> started;
        ThreadPool pool(1, 8, 2);

        ANSEKAI_CHECK(pool.submit("flood", [&] { started.set_value(); gate.wait(); }));
        started.get_future().wait();
        ANSEKAI_CHECK(pool.submit("flood", [] {}));
        ANSEKAI_CHECK(pool.submit("flood", [] {}));
        ANSEKAI_CHECK(!pool.submit("flood", [] {}));
        ANSEKAI_CHECK(pool.submit("quiet", [] {}));
        // The jobs of the server itself have no limit but the one of the queue
        for (int index = 0; index < 5; index++)
        {
            ANSEKAI_CHECK(pool.submit([] {}));
        }

        ANSEKAI_CHECK(!pool.submit([] {}));
        open.set_value();
    }

    // Slow jobs of one group hold only its share of the threads, however many lanes it has, and the queue keeps room for the others
    void group_limits()
    {
        std::promise<void> open;
        std::shared_future<void> gate = open.get_future().share();
        std::atomic<int> slow = 0;
        std::promise<void> quick;
        std::atomic<int> done = 0;
        ThreadPool pool(4, {.queue = 32, .lane = 4, .group = 8, .running = 2});

        for (int index = 0; index < 10; index++)
        {
            pool.submit(Lane{"flood " + std::to_string(index), "flood"}, [&] { slow++; gate.wait(); done++; });
        }

        // Two run, eight wait: the queue of the group is full in every lane of it
        while (slow < 2)
        {
            std::this_thread::yield();
        }

        while (pool.submit(Lane{"flood more", "flood"}, [&] { slow++; gate.wait(); done++; }))
        {
        }

        ANSEKAI_CHECK(!pool.submit(Lane{"flood again", "flood"}, [] {}));
        ANSEKAI_CHECK(pool.submit(Lane{"quiet", "quiet"}, [&] { quick.set_value(); }));
        ANSEKAI_CHECK(quick.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready);
        ANSEKAI_CHECK(slow == 2);
        open.set_value();

        while (done < 10)
        {
            std::this_thread::yield();
        }
    }

    // One lane has so many threads at once, the other lanes of its group take the rest
    void lane_threads()
    {
        std::promise<void> open;
        std::shared_future<void> gate = open.get_future().share();
        std::atomic<int> slow = 0;
        std::promise<void> quick;
        ThreadPool pool(4, {.queue = 32, .lane = 8, .group = 16, .running = 0, .lane_running = 2});

        for (int index = 0; index < 6; index++)
        {
            ANSEKAI_CHECK(pool.submit(Lane{"flood", "home"}, [&] { slow++; gate.wait(); }));
        }

        ANSEKAI_CHECK(pool.submit(Lane{"quiet", "home"}, [&] { quick.set_value(); }));
        ANSEKAI_CHECK(quick.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready);

        // The quiet one may be done before the second of the flood began
        while (slow < 2)
        {
            std::this_thread::yield();
        }

        ANSEKAI_CHECK(slow == 2);
        open.set_value();

        while (slow < 6)
        {
            std::this_thread::yield();
        }
    }
} // namespace

int main()
{
    lanes_take_turns();
    lane_limit();
    group_limits();
    lane_threads();

    std::puts("thread pool tests passed");
}
