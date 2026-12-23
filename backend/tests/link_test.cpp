#include "ansekai/link/sessions.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using ansekai::link::Cipher;
using ansekai::link::Session;
using ansekai::link::SessionTable;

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
    // Messages that come before their turn wait, near their turn and only so many bytes of them
    void messages_wait_for_their_turn()
    {
        SessionTable table;
        auto session = table.create("game", Cipher::ChaCha20Poly1305, true, "10.0.0.1");
        std::string text(16 * 1024, 'x');

        ANSEKAI_CHECK(session->wait(3, text) && session->wait(2, text) && session->wait(5, text));
        ANSEKAI_CHECK(!session->take_next());
        ANSEKAI_CHECK(!session->wait(1000, "far ahead"));
        ANSEKAI_CHECK(session->wait(4, text));
        ANSEKAI_CHECK(!session->wait(6, "one more byte than fits"));
        ANSEKAI_CHECK(session->waiting_bytes == 4 * text.size() && *session->held == 4 * text.size());

        // The first one came: the ones behind it have their turn in order, and their room is free again
        for (uint32_t id = 2; id <= 5; id++)
        {
            session->next_id = id;
            ANSEKAI_CHECK(session->take_next() == text);
        }

        ANSEKAI_CHECK(session->waiting_bytes == 0 && *session->held == 0);

        // One that never comes takes those behind it along after a while
        session->next_id = 6;
        ANSEKAI_CHECK(session->wait(7, text));
        session->give_up_waiting(std::chrono::steady_clock::now() + std::chrono::seconds(5));
        ANSEKAI_CHECK(session->waiting.size() == 1);
        session->give_up_waiting(std::chrono::steady_clock::now() + std::chrono::seconds(11));
        ANSEKAI_CHECK(session->waiting.empty() && *session->held == 0);
    }

    // Answers are kept for a client that asks again, the oldest go and the newest always stays
    void answers_are_kept()
    {
        SessionTable table;
        auto held = table.create("game", Cipher::ChaCha20Poly1305, true, "10.0.0.1")->held;

        {
            auto session = table.create("game", Cipher::ChaCha20Poly1305, true, "10.0.0.1");

            for (uint32_t id = 1; id <= 100; id++)
            {
                session->keep_answer(id, "small");
            }

            ANSEKAI_CHECK(session->responses.size() == 64 && session->responses.contains(100) && !session->responses.contains(36));
            session->keep_answer(101, std::string(1024 * 1024, 'x'));
            ANSEKAI_CHECK(session->responses.size() == 1 && session->responses.contains(101));
            ANSEKAI_CHECK(*held == 1024 * 1024);
            table.remove_game("game");
        }

        // An answer of a session without an order may be older than those before it, it stays too
        {
            auto session = table.create("game", Cipher::ChaCha20Poly1305, false, "10.0.0.1");

            for (uint32_t id = 2; id <= 65; id++)
            {
                session->keep_answer(id, "small");
            }

            session->keep_answer(1, "late");
            ANSEKAI_CHECK(session->responses.size() == 64 && session->responses.contains(1) && !session->responses.contains(2));
            table.remove_game("game");
        }

        // A session that is gone keeps nothing
        ANSEKAI_CHECK(*held == 0);
    }

    // One address and one game have a part of the table, the others find room
    void the_table_is_shared()
    {
        SessionTable table;
        std::vector<std::shared_ptr<Session>> sessions;

        while (auto session = table.create("game", Cipher::ChaCha20Poly1305, true, "2001:db8:1:2::" + std::to_string(sessions.size() + 1)))
        {
            sessions.push_back(session);
        }

        ANSEKAI_CHECK(sessions.size() == 512);
        ANSEKAI_CHECK(table.create("other", Cipher::ChaCha20Poly1305, true, "2001:db8:1:2::9999") == nullptr);
        ANSEKAI_CHECK(table.create("game", Cipher::ChaCha20Poly1305, true, "10.0.0.1") != nullptr);

        std::size_t of_game = sessions.size() + 1;

        for (int address = 0; of_game < 30000; address++)
        {
            int made = 0;

            while (made < 500 && table.create("game", Cipher::ChaCha20Poly1305, true, "10.1." + std::to_string(address / 250) + "." + std::to_string(address % 250)))
            {
                made++;
            }

            of_game += static_cast<std::size_t>(made);

            if (made < 500)
            {
                break;
            }
        }

        ANSEKAI_CHECK(of_game == 20000);
        ANSEKAI_CHECK(table.create("quiet", Cipher::ChaCha20Poly1305, true, "10.2.0.1") != nullptr);

        // A game that stops gives all of it back, to its addresses too
        table.remove_game("game");
        ANSEKAI_CHECK(table.create("other", Cipher::ChaCha20Poly1305, true, "2001:db8:1:2::9999") != nullptr);
    }
} // namespace

int main()
{
    messages_wait_for_their_turn();
    answers_are_kept();
    the_table_is_shared();

    std::puts("link tests passed");
}
