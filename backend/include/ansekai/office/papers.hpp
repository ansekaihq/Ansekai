#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/office/rules.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ansekai::office
{
    // The number of the office this server stands under: of a main its own one, of a node the highest it knows. 1 when nothing was ever brought back
    int64_t number(db::Database &database);
} // namespace ansekai::office

// Which machine is the main. A main that comes back out of a copy brings a paper with a higher number, signed with the root key of the owner. The members keep
// it for good and take orders from nobody else, and a main that hears of one steps down: it asks before it opens a port, once a minute and before each charge
namespace ansekai::office::papers
{
    void configure(const core::Config &config);

    // Read what this server knows and ask every other member, before a port opens and before a migration runs. closed() is right after it
    void start(db::Database &database);

    // Write down that this start came after the ones before it, start() can't on a server that has no network or no table yet
    void note_start(db::Database &database);

    // How often a main asks the others
    std::chrono::seconds every();

    // Why this server isn't the main anymore, empty while it is one or never was
    std::string closed();

    // The same for every request, it never blocks
    bool is_closed();

    // What a member said to the question whether this server is still the main
    struct Answer
    {
        std::string member;
        bool counts = true; // One only gossip knows is told and never counted
        rules::Said said;
        nlohmann::json body;
    };

    // Ask every other member, once a minute, and tell the admins when too few say yes. A main that hears of a newer one ends: its next start stays closed
    std::vector<Answer> look_around(db::Database &database);

    // May the main send what waited since before its start, ask Amazon, and give out releases: another member said lately that it is the main. Always true on a node
    bool may_send();

    // May it take money: asked now, more than half of the members have to say yes. Never in the first moments after a start, a second machine with a copy of this
    // disk shows itself in that time
    bool may_charge(db::Database &database);

    // The key an order to a member is signed with: the one of the paper once the member knows it. Empty before that, then it is the one of the tickets
    std::string signing_key(const std::string &member);

    // A member is out: another server may get its name, and that one doesn't know the paper yet
    void forget(db::Database &database, const std::string &member);

    // The key an order has to be signed with here, empty while no paper is known: then it is the one of the tickets
    std::string order_key();

    // Show that a text is of the main of now, null without a paper. Whoever knows a paper takes a text only with it, everybody else takes any
    nlohmann::json proof_of(const std::string &text);
    bool proven(const nlohmann::json &proof, const std::string &text);

    // The highest paper this server knows as others get it, null when there is none
    nlohmann::json shown();

    // Somebody showed a paper. Who it was doesn't matter, only the root key counts
    void hear(const nlohmann::json &paper);

    // Make a paper the one of this server, in the transaction that brings a main back. It throws with the reason when it isn't one for this main
    void take(db::Database &database, const std::string &body, const std::string &signature, const std::string &private_key);

    // Is there a root key that could sign a paper for this server
    bool has_root_key();

    // Something of money happened: the number of it goes up, inside the transaction it happened in. The file beside the database gets it once that is kept, or
    // before a card is charged
    void count_money(db::Database &database);
    void keep_money();

    // Did somebody put an older database under this server: it knows less of money than the file. Asked once at the start, take_money() says it was seen to
    bool older_database(db::Database &database);
    void take_money(db::Database &database);

    // For the owner on the command line: number, name, paper, and whether and why it is closed
    nlohmann::json said(db::Database &database);

    void add_routes(http::Router &router);
} // namespace ansekai::office::papers
