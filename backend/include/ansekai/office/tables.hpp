#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

// Every table of the database: whose it is, what of it goes into the log of changes of a main, and what may be taken back out of it. A test refuses a table
// that stands on no line here
namespace ansekai::office
{
    enum class Belongs
    {
        Main,   // Accounts, payments, the site: only a main has rows in it
        Both,   // A part is the main's and a part each server's own
        Game,   // The inside of a game, it lives where the game does
        Server, // This machine alone
    };

    enum class Kept
    {
        Rows, // Every change
        Gone, // Only rows that go: the server writes them again all the time, and its numbers of a minute ago help nobody
        No,
    };

    enum class Back
    {
        Rows,    // Rows that are gone, and what changed in those that are there
        Changes, // Only what changed
        Money,   // Only rows that are gone, and only after the name of the table was typed. An older state of a payment could charge a card twice
        No,
    };

    struct Table
    {
        std::string_view name;
        Belongs belongs = Belongs::Main;
        Kept kept = Kept::No;
        Back back = Back::No;
        std::string_view key = {};    // The columns that name a row, with a space between them
        std::string_view apart = {};  // Columns that never go in: pictures, counters, what is this server's own
        std::string_view marked = {}; // Columns of which only a hash goes in. Of a row that goes they are kept as they were, for its way back
        std::string_view fixed = {};  // Columns a row that is there keeps, whatever they were before
    };

    // In an order in which rows can come back: an account before what hangs on it
    std::span<const Table> tables();

    // Null for a name that isn't there
    const Table *table_named(std::string_view name);

    // The words of a list with a space between them
    std::vector<std::string> words_of(std::string_view list);

    // A name for SQL in quotes
    std::string quoted(std::string_view name);

    struct Column
    {
        std::string name;
        std::string type;
    };

    // The columns of a table that go into the log
    std::vector<Column> kept_columns(const Table &table, const std::vector<Column> &all);

    // A SELECT list with those columns of the row called `alias`. Moments are written in UTC and marked ones as their hash, so that the same row is the same
    // text for everybody, whatever a connection is set to
    std::string row_of(const Table &table, const std::vector<Column> &columns, std::string_view alias);

    // The key of a row as SQL, out of a row that was made by row_of
    std::string key_of(const Table &table, std::string_view alias);

    // The function and the triggers of a table as SQL, one statement each
    std::vector<std::string> trigger_sql(const Table &table, const std::vector<Column> &columns);

    // The names of its triggers
    std::vector<std::string> trigger_names(const Table &table);
} // namespace ansekai::office
