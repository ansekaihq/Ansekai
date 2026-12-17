#include "ansekai/core/thread_pool.hpp"

#include <cstdio>
#include <cstdlib>
#include <future>
#include <mutex>
#include <string>
#include <vector>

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
        ANSEKAI_CHECK(pool.submit([] {}));
        open.set_value();
    }
} // namespace

int main()
{
    lanes_take_turns();
    lane_limit();

    std::puts("thread pool tests passed");
}
