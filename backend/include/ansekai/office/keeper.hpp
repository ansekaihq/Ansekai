#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/office/tables.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The steps of the log of changes: each is a transaction of its own and leaves everything right wherever it is cut. office/log.cpp says when which one runs
namespace ansekai::office::keeper
{
    // How many times the time between two looks the triggers may write without the server
    inline constexpr int kLooksOfWord = 10;

    // Let the triggers write for some more time. False when it ran out meanwhile: somebody may have changed something without a line
    bool lengthen(db::Database &database, std::chrono::seconds look);

    // Begin, also after a time without the log: every table gets a new shadow, the lines from before stay. True when it was turned off before
    bool begin(db::Database &database, std::chrono::seconds look);

    // No trigger writes from here on, what is there stays. True when it is news
    bool end(db::Database &database, std::string_view why);

    // Everything a log that is off holds goes, and the disk has its room back. False while somebody reads it, like the backup of the night
    bool clear(db::Database &database);

    // Make the triggers that are missing or were made for other columns, each table alone and only while nobody is in the way for long. Those that have to
    // wait, with the reason
    std::vector<std::string> arm(db::Database &database);

    // The same for the tables a migration changed, inside its transaction, which holds them already
    void follow_migration(db::Database &database);

    // PostgreSQL takes no column away that a trigger names, and gives it no other type. In front of a migration that wants to: the triggers that name some go,
    // follow_migration makes them again behind it
    void step_aside(db::Database &database);

    // Take every trigger away, from a server that writes no log. True when none is left
    bool disarm(db::Database &database);

    // Give the lines that are there a number and play them on the shadows, how many there were. Nothing while another server does it
    std::optional<int64_t> number(db::Database &database);

    // Make the shadow of one table that has none. False when there was nothing to do, or somebody who began to write before the log did is still at it
    bool copy_one(db::Database &database);

    // Compare a table with its shadow, how many rows differ. Those that do are put right. Nothing when it has no shadow yet
    std::optional<int64_t> compare(db::Database &database, const Table &table);

    // Tables with rows that weren't what the lines said, and how many, since the last time this was asked. Their shadow was put right already
    std::map<std::string, int64_t> missed(db::Database &database);

    // Tables that weren't compared since `since`, a moment as PostgreSQL reads it
    std::vector<const Table *> not_compared(db::Database &database, const std::string &since);

    // Lines the triggers couldn't write since their time was lengthened last. The log keeps where it was
    int64_t lost(db::Database &database);

    struct Room
    {
        int64_t bytes = 0;           // On the disk, everything of the log
        int64_t hours = 0;           // How far the lines reach back
        bool shortened = false;      // Lines went before their time because there were too many
        std::string most;            // Which table the most lines are of
    };

    // Lines older than seven days go. So do the oldest ones when there are more than `most` bytes of them, but first those of rows that were changed again
    // and again: who fills the log with one row loses only what is of that row
    Room sweep(db::Database &database, int64_t most);
} // namespace ansekai::office::keeper
