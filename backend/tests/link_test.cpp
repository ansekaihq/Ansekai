#include "ansekai/link/sessions.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

using ansekai::link::Cipher;
using ansekai::link::Session;
using ansekai::link::SessionTable;
using ansekai::link::Transport;
using ansekai::link::Turn;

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
    using Clock = std::chrono::steady_clock;

    std::shared_ptr<Session> session_of(SessionTable &table, bool once, Transport via = Transport::Udp)
    {
        auto session = table.create("game", Cipher::ChaCha20Poly1305, true, "10.0.0.1");

        session->once = once;
        session->via = via;

        return session;
    }

    // A call comes: does it wait, and which ones have their turn now
    std::vector<uint32_t> comes(Session &session, uint32_t id, Clock::time_point now, Turn turn = Turn::Ordered)
    {
        std::vector<uint32_t> ran;

        if (session.is_new(id) && (turn == Turn::Passes || session.wait(id, "text", turn)))
        {
            session.came(id, now);
        }

        while (auto next = session.turn(now))
        {
            session.take(*next);
            ran.push_back(*next);
        }

        return ran;
    }

    using Ids = std::vector<uint32_t>;

    constexpr std::size_t kEntry = 96; // What a session counts for a message that waits besides its text

    // Messages that come before their turn wait, only so many bytes of them, and run in the order they were sent
    void messages_wait_for_their_turn()
    {
        SessionTable table;
        auto session = session_of(table, false);
        auto now = Clock::now();
        std::string text(16 * 1024 - kEntry, 'x');

        for (uint32_t id : {3, 2, 5, 4})
        {
            ANSEKAI_CHECK(session->is_new(id) && session->wait(id, text, Turn::Ordered));
            session->came(id, now);
            ANSEKAI_CHECK(!session->is_new(id) && !session->turn(now));
        }

        ANSEKAI_CHECK(!session->wait(6, "one more byte than fits", Turn::Ordered) && session->is_new(6));
        ANSEKAI_CHECK(session->waiting_bytes == 64 * 1024 && *session->held == 64 * 1024);

        // Everything of a module is sent until its answer comes, nothing passes one that is missing however long that takes
        ANSEKAI_CHECK(!session->turn(now + std::chrono::hours(1)));

        // The first one came: all have their turn in order, and their room is free again
        session->came(1, now);

        for (uint32_t id = 2; id <= 5; id++)
        {
            ANSEKAI_CHECK(session->turn(now) == id && session->take(id) == text);
        }

        ANSEKAI_CHECK(!session->turn(now) && session->waiting_bytes == 0 && *session->held == 0 && session->next_id == 6);

        // A client that says nothing for a while loses what waited, the same message again is a new one
        ANSEKAI_CHECK(session->wait(7, text, Turn::Ordered));
        session->came(7, now);
        session->last_seen = now;
        session->give_up_waiting(now + std::chrono::seconds(5));
        ANSEKAI_CHECK(session->waiting.size() == 1);
        session->give_up_waiting(now + std::chrono::seconds(11));
        ANSEKAI_CHECK(session->waiting.empty() && *session->held == 0 && session->is_new(7) && session->is_new(6) && !session->is_new(5));
        ANSEKAI_CHECK((comes(*session, 7, now).empty() && comes(*session, 6, now) == Ids{6, 7} && comes(*session, 7, now).empty()));

        // In a room it runs when it comes, late
        auto room = session_of(table, true);

        ANSEKAI_CHECK(comes(*room, 3, now).empty());
        room->last_seen = now;
        room->give_up_waiting(now + std::chrono::seconds(11));
        ANSEKAI_CHECK((room->waiting.empty() && comes(*room, 3, now) == Ids{3} && comes(*room, 1, now) == Ids{1} && comes(*room, 3, now).empty()));
    }

    // A session of a room goes on without a message that was sent once and got lost
    void a_lost_move_holds_up_nothing()
    {
        SessionTable table;
        auto session = session_of(table, true);
        auto now = Clock::now();
        auto after = [now](int ms) { return now + std::chrono::milliseconds(ms); };

        ANSEKAI_CHECK((comes(*session, 1, now) == Ids{1}));

        // 2 is lost: inputs behind it go on, a call waits for it a moment, it may be a call whose first packet got lost
        ANSEKAI_CHECK((comes(*session, 3, now, Turn::Follows) == Ids{3}));
        ANSEKAI_CHECK(comes(*session, 4, after(10)).empty());
        ANSEKAI_CHECK(comes(*session, 5, after(20), Turn::Follows).empty()); // It stays behind the call before it
        ANSEKAI_CHECK(comes(*session, 6, after(30), Turn::Passes).empty() && !session->is_new(6));
        ANSEKAI_CHECK(comes(*session, 4, after(340)).empty());
        ANSEKAI_CHECK((comes(*session, 4, after(360)) == Ids{4, 5}));
        ANSEKAI_CHECK(session->next_id == 7 && session->ahead.empty());

        // It was a call after all: it runs once, and nothing else runs again
        ANSEKAI_CHECK((comes(*session, 2, after(400)) == Ids{2}));
        ANSEKAI_CHECK(comes(*session, 2, after(400)).empty() && comes(*session, 3, after(400)).empty() && comes(*session, 6, after(400)).empty());

        // One that comes in time keeps its place
        ANSEKAI_CHECK(comes(*session, 8, after(500)).empty());
        ANSEKAI_CHECK((comes(*session, 7, after(700)) == Ids{7, 8}));

        // A gap that is old holds up no call, however long ago the last call was
        comes(*session, 10, after(1000), Turn::Passes);
        comes(*session, 12, after(1100), Turn::Passes);
        ANSEKAI_CHECK((comes(*session, 13, after(1500)) == Ids{13}));
        ANSEKAI_CHECK((session->missed == std::map<uint32_t, uint32_t>{{9, 9}, {11, 11}}));

        // The time of a gap goes on when one of the calls in it comes again
        ANSEKAI_CHECK(comes(*session, 30, after(2000)).empty() && comes(*session, 20, after(2300)).empty());
        ANSEKAI_CHECK((comes(*session, 20, after(2360)) == Ids{20, 30}));

        // The network was away for thousands of moves, a call from before that still runs once
        comes(*session, 9000, after(3000), Turn::Passes);
        comes(*session, 9001, after(3400), Turn::Passes);
        ANSEKAI_CHECK(session->next_id == 9002 && session->missed.size() <= 8);
        ANSEKAI_CHECK((comes(*session, 31, after(3500)) == Ids{31} && comes(*session, 5000, after(3500)) == Ids{5000} && comes(*session, 8999, after(3500)) == Ids{8999}));
        ANSEKAI_CHECK(comes(*session, 31, after(3600)).empty() && comes(*session, 5000, after(3600)).empty() && comes(*session, 8999, after(3600)).empty());
        ANSEKAI_CHECK(session->is_new(4999) && session->is_new(5001) && !session->is_new(30));

        // Nothing comes out of order on TCP, what is missing there was never sent
        auto stream = session_of(table, true, Transport::Tcp);

        ANSEKAI_CHECK((comes(*stream, 1, now) == Ids{1} && comes(*stream, 5, now) == Ids{5} && comes(*stream, 6, now, Turn::Follows) == Ids{6}));
    }

    // A client that makes gaps on purpose costs nothing, and only itself loses by it
    void gaps_stay_small()
    {
        SessionTable table;
        auto session = session_of(table, true);
        auto now = Clock::now();

        for (uint32_t id = 2; id < 200000; id += 2)
        {
            comes(*session, id, now, Turn::Passes);
            ANSEKAI_CHECK(session->ahead.size() <= 65 && session->missed.size() <= 256);
        }

        comes(*session, 4000000000u, now, Turn::Passes);
        ANSEKAI_CHECK((comes(*session, 4000000001u, now + std::chrono::seconds(1)) == Ids{4000000001u}));
        ANSEKAI_CHECK(session->missed.size() <= 256 && session->missed.rbegin()->second == 3999999999u);

        // The last numbers there are
        comes(*session, 0xffffffffu, now, Turn::Passes);
        ANSEKAI_CHECK(comes(*session, 0, now).empty());

        // Over UDP the next 32 of a module wait. The one after them finds no room and is new when it comes again
        auto full = session_of(table, false);

        for (uint32_t id = 2; id <= 33; id++)
        {
            comes(*full, id, now);
        }

        comes(*full, 34, now);
        ANSEKAI_CHECK(full->waiting.size() == 32 && full->is_new(34) && comes(*full, 1, now).size() == 33 && *full->held == 0);
        ANSEKAI_CHECK((comes(*full, 34, now) == Ids{34}));

        // While a call runs nothing has its turn. Over TCP 256 wait, and the gaps of one that leaves out every second number stay few, of a module too
        for (bool once : {true, false})
        {
            auto busy = session_of(table, once, Transport::Tcp);

            for (uint32_t id = 1; id <= 20000; id += 2)
            {
                busy->wait(id, "text", Turn::Ordered);
                busy->came(id, now);
            }

            ANSEKAI_CHECK(busy->waiting.size() == 256 && busy->ahead.size() <= 64 && busy->missed.size() <= 256);
        }

        // One that sends backwards always has the lowest, only one of them goes over the limits
        for (bool once : {true, false})
        {
            auto backwards = session_of(table, once, Transport::Tcp);

            ANSEKAI_CHECK((comes(*backwards, 1000, now) == Ids{1000}));

            for (uint32_t id = 999; id > 700; id--)
            {
                if (backwards->wait(id, std::string(16 * 1024, 'x'), Turn::Ordered))
                {
                    backwards->came(id, now);
                }
            }

            ANSEKAI_CHECK(backwards->waiting_bytes <= 64 * 1024 && backwards->turn(now) == backwards->waiting.begin()->first);
        }

        // Late ones that leave out every second number cut what was skipped in pieces, only so many are kept
        auto pieces = session_of(table, true);

        comes(*pieces, 4000000000u, now, Turn::Passes);
        comes(*pieces, 4000000001u, now + std::chrono::seconds(1), Turn::Passes);

        for (uint32_t id = 3; id < 200000; id += 2)
        {
            comes(*pieces, id, now, Turn::Passes);
            ANSEKAI_CHECK(pieces->missed.size() <= 256);
        }

        // The memory of all sessions is full: one message more finds room when it is the one the others wait for
        auto last = session_of(table, false);

        ANSEKAI_CHECK(comes(*last, 2, now).empty());
        *last->held += 256 * 1024 * 1024;
        ANSEKAI_CHECK(!last->wait(3, "text", Turn::Ordered) && last->wait(1, "text", Turn::Ordered));
        last->came(1, now);
        ANSEKAI_CHECK(!last->wait(3, "text", Turn::Ordered) && last->turn(now) == 1);
        *last->held -= 256 * 1024 * 1024;

        // And a room goes on without a lost move all the same
        auto poor = session_of(table, true);

        *poor->held += 256 * 1024 * 1024;
        ANSEKAI_CHECK((comes(*poor, 1, now) == Ids{1} && comes(*poor, 3, now).empty() && comes(*poor, 4, now).empty()));
        ANSEKAI_CHECK((comes(*poor, 4, now + std::chrono::milliseconds(360)) == Ids{3} && comes(*poor, 4, now + std::chrono::milliseconds(700)) == Ids{4}));
        *poor->held -= 256 * 1024 * 1024;

        // A hundred calls of a room at once all find a place and keep their order
        auto burst = session_of(table, true);

        for (uint32_t id = 1; id <= 100; id++)
        {
            ANSEKAI_CHECK(burst->is_new(id) && burst->wait(id, "text", Turn::Ordered));
            burst->came(id, now);
        }

        for (uint32_t id = 1; id <= 100; id++)
        {
            ANSEKAI_CHECK(burst->turn(now) == id);
            burst->take(id);
        }
    }

    // One packet of 144 a second is lost, and nobody sends anything again: only that one is missing afterwards
    void one_lost_input()
    {
        SessionTable table;
        auto session = session_of(table, true);
        auto now = Clock::now();
        std::set<uint32_t> ran;

        for (uint32_t id = 1; id <= 1000; id++)
        {
            if (id != 100)
            {
                std::ranges::copy(comes(*session, id, now + std::chrono::milliseconds(id * 1000 / 144)), std::inserter(ran, ran.end()));
            }
        }

        ANSEKAI_CHECK(ran.size() == 999 && !ran.contains(100) && !session->goes_on());

        // The last ones of a player who lets go behind a lost one: the server knows when they go on
        comes(*session, 1002, now);
        ANSEKAI_CHECK(session->goes_on() == now + std::chrono::milliseconds(350) && !session->turn(now));
        ANSEKAI_CHECK(session->turn(*session->goes_on()) == 1002);
    }

    // Players on a bad network: packets get lost, come late and twice. Every call runs once, those of a module in their order, and no move waits
    void a_bad_network(unsigned seed, bool once, double loss)
    {
        struct Packet
        {
            Clock::time_point at;
            uint32_t id;
            Turn turn;
        };

        std::mt19937 random(seed);
        std::uniform_real_distribution<double> chance(0, 1);
        SessionTable table;
        auto session = session_of(table, once);
        auto start = Clock::now();
        std::vector<Packet> packets;
        std::map<uint32_t, Turn> sent;

        for (uint32_t id = 1; id <= 400; id++)
        {
            Turn turn = !once || chance(random) < 0.2 ? Turn::Ordered : chance(random) < 0.5 ? Turn::Follows : Turn::Passes;
            sent[id] = turn;

            // A call goes again every 250 ms until it was heard, the rest once
            for (int again = 0; again < (turn == Turn::Ordered ? 60 : 1); again++)
            {
                if (chance(random) >= loss)
                {
                    auto at = start + std::chrono::microseconds(id * 16000 + again * 250000 + static_cast<int>(chance(random) * 60000));
                    packets.push_back({at, id, turn});
                }
            }
        }

        std::ranges::sort(packets, {}, &Packet::at);

        std::map<uint32_t, int> ran;
        Ids order;

        for (const Packet &packet : packets)
        {
            bool fresh = session->is_new(packet.id);

            for (uint32_t id : comes(*session, packet.id, packet.at, packet.turn))
            {
                ran[id]++;

                if (sent[id] == Turn::Ordered)
                {
                    order.push_back(id);
                }
            }

            if (packet.turn == Turn::Passes)
            {
                ran[packet.id] += fresh ? 1 : 0;
            }
        }

        std::set<uint32_t> arrived;

        for (const Packet &packet : packets)
        {
            arrived.insert(packet.id);
        }

        for (uint32_t id = 1; id <= 400; id++)
        {
            ANSEKAI_CHECK(ran[id] == (arrived.contains(id) ? 1 : 0));
        }

        ANSEKAI_CHECK(once || std::ranges::is_sorted(order));
        ANSEKAI_CHECK(session->waiting.empty() && session->waiting_bytes == 0 && *session->held == 0);
    }

    // Answers are kept for a client that asks again, the oldest go and the newest always stays
    void answers_are_kept()
    {
        SessionTable table;
        auto held = table.create("game", Cipher::ChaCha20Poly1305, true, "10.0.0.1")->held;
        auto now = Clock::now();

        {
            auto session = table.create("game", Cipher::ChaCha20Poly1305, true, "10.0.0.1");

            for (uint32_t id = 1; id <= 400; id++)
            {
                session->keep_answer(id, "small", now);
            }

            // Many calls end at once behind one that took long, each of their clients may still ask
            ANSEKAI_CHECK(session->responses.size() == 320 && session->responses.contains(400) && !session->responses.contains(80));

            // Later only the last ones stay
            session->keep_answer(401, "small", now + std::chrono::seconds(13));
            ANSEKAI_CHECK(session->responses.size() == 64 && session->responses.contains(401) && !session->responses.contains(337) && *held == 64 * 5);
            session->keep_answer(402, std::string(1024 * 1024, 'x'), now);
            ANSEKAI_CHECK(session->responses.size() == 1 && session->responses.contains(402));
            ANSEKAI_CHECK(*held == 1024 * 1024);
            table.remove_game("game");
        }

        // An answer of a session without an order may be older than those before it, it stays too
        {
            auto session = table.create("game", Cipher::ChaCha20Poly1305, false, "10.0.0.1");

            for (uint32_t id = 2; id <= 321; id++)
            {
                session->keep_answer(id, "small", now);
            }

            session->keep_answer(1, "late", now);
            ANSEKAI_CHECK(session->responses.size() == 320 && session->responses.contains(1) && !session->responses.contains(2));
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
    a_lost_move_holds_up_nothing();
    gaps_stay_small();
    one_lost_input();

    for (unsigned seed = 1; seed <= 200; seed++)
    {
        a_bad_network(seed, seed % 2 == 0, 0.1 * (seed % 4));
    }

    answers_are_kept();
    the_table_is_shared();

    std::puts("link tests passed");
}
